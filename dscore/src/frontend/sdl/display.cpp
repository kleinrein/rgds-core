// SPDX-License-Identifier: GPL-3.0-or-later
#include "frontend/sdl/gpu_present.h"
#include "display.h"
#include "display_wl.h"
#include "kms_flips.h"
#include "native_scanout.h"
#include "present_thread.h"
#include "rgds_frontend_ui.hpp"
#include "core/gpu/kernels.h"
#include "core/gpu/rgds_hd2d_rules.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstddef>
#include <cstring>

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define DS_ROT_NEON 1
#else
#define DS_ROT_NEON 0
#endif

namespace ds::sdl {

// View rects go to SDL as SDL_Rect.
static_assert(sizeof(frontend::Rect) == sizeof(SDL_Rect) && offsetof(frontend::Rect, w) == offsetof(SDL_Rect, w) &&
                  offsetof(frontend::Rect, h) == offsetof(SDL_Rect, h),
              "frontend::Rect must match SDL_Rect");

// ---- rotation ----------------------------------------------------------------
// Same mapping the display-engine tier uses (display_disp.cpp), so DS_ROTATE
// means the same on both: 270: dst[py][px] = src[px][lw-1-py]; 90:
// dst[py][px] = src[lh-1-px][py]; 180: dst[py][px] = src[lh-1-py][lw-1-px].
// Presented memory is uncached on the scanout tiers, so 90/270 store whole
// 64-byte lines via 4x4 NEON transposes; edges go scalar.
namespace {

#if DS_ROT_NEON
inline void tr4(uint32x4_t r0, uint32x4_t r1, uint32x4_t r2, uint32x4_t r3, uint32x4_t& c0, uint32x4_t& c1,
                uint32x4_t& c2, uint32x4_t& c3) {
  const uint32x4x2_t a = vtrnq_u32(r0, r1), b = vtrnq_u32(r2, r3);
  c0 = vcombine_u32(vget_low_u32(a.val[0]), vget_low_u32(b.val[0]));
  c1 = vcombine_u32(vget_low_u32(a.val[1]), vget_low_u32(b.val[1]));
  c2 = vcombine_u32(vget_high_u32(a.val[0]), vget_high_u32(b.val[0]));
  c3 = vcombine_u32(vget_high_u32(a.val[1]), vget_high_u32(b.val[1]));
}
#endif

void rot270(const u32* src, int lw, int lh, u32* dst, int dp) {
  int sy = 0, sxb = 0;
#if DS_ROT_NEON
  const int lh16 = lh & ~15, lw4 = lw & ~3;
  for (; sy < lh16; sy += 16) {
    const u32* r = src + static_cast<size_t>(sy) * lw;
    for (int sx = 0; sx < lw4; sx += 4) {
      uint32x4_t c[4][4];
      for (int g = 0; g < 4; ++g) {
        const u32* p = r + g * 4 * lw + sx;
        tr4(vld1q_u32(p), vld1q_u32(p + lw), vld1q_u32(p + 2 * lw), vld1q_u32(p + 3 * lw), c[0][g], c[1][g], c[2][g],
            c[3][g]);
      }
      for (int j = 0; j < 4; ++j) {
        u32* o = dst + static_cast<size_t>(lw - 1 - (sx + j)) * dp + sy;
        vst1q_u32(o, c[j][0]);
        vst1q_u32(o + 4, c[j][1]);
        vst1q_u32(o + 8, c[j][2]);
        vst1q_u32(o + 12, c[j][3]);
      }
    }
  }
  sxb = lw4;
#endif
  for (int y = sy; y < lh; ++y) {
    for (int x = 0; x < lw; ++x) {
      dst[static_cast<size_t>(lw - 1 - x) * dp + y] = src[static_cast<size_t>(y) * lw + x];
    }
  }
  for (int y = 0; y < sy; ++y) {
    for (int x = sxb; x < lw; ++x) {
      dst[static_cast<size_t>(lw - 1 - x) * dp + y] = src[static_cast<size_t>(y) * lw + x];
    }
  }
}

void rot90(const u32* src, int lw, int lh, u32* dst, int dp) {
  int sy = 0, sxb = 0;
#if DS_ROT_NEON
  const int lh16 = lh & ~15, lw4 = lw & ~3;
  for (; sy < lh16; sy += 16) {
    const u32* r = src + static_cast<size_t>(sy) * lw;
    for (int sx = 0; sx < lw4; sx += 4) {
      uint32x4_t c[4][4];
      for (int g = 0; g < 4; ++g) {
        const u32* p = r + g * 4 * lw + sx;
        tr4(vld1q_u32(p + 3 * lw), vld1q_u32(p + 2 * lw), vld1q_u32(p + lw), vld1q_u32(p), c[0][g], c[1][g], c[2][g],
            c[3][g]);
      }
      for (int j = 0; j < 4; ++j) {
        u32* o = dst + static_cast<size_t>(sx + j) * dp + (lh - 16 - sy);
        vst1q_u32(o, c[j][3]);
        vst1q_u32(o + 4, c[j][2]);
        vst1q_u32(o + 8, c[j][1]);
        vst1q_u32(o + 12, c[j][0]);
      }
    }
  }
  sxb = lw4;
#endif
  for (int y = sy; y < lh; ++y) {
    for (int x = 0; x < lw; ++x) {
      dst[static_cast<size_t>(x) * dp + (lh - 1 - y)] = src[static_cast<size_t>(y) * lw + x];
    }
  }
  for (int y = 0; y < sy; ++y) {
    for (int x = sxb; x < lw; ++x) {
      dst[static_cast<size_t>(x) * dp + (lh - 1 - y)] = src[static_cast<size_t>(y) * lw + x];
    }
  }
}

void rot180(const u32* src, int lw, int lh, u32* dst, int dp) {
  for (int y = 0; y < lh; ++y) {
    const u32* r = src + static_cast<size_t>(lh - 1 - y) * lw;
    u32* o = dst + static_cast<size_t>(y) * dp;
    for (int x = 0; x < lw; ++x) {
      o[x] = r[lw - 1 - x];
    }
  }
}

} // namespace

void Display::rotate_out(u32* dst, u32 dst_pitch) const {
  const u32* src = stage_.data();
  const int lw = scaled_w_, lh = scaled_h_, dp = static_cast<int>(dst_pitch);
  switch (rot_) {
  case 90:
    rot90(src, lw, lh, dst, dp);
    break;
  case 180:
    rot180(src, lw, lh, dst, dp);
    break;
  case 270:
    rot270(src, lw, lh, dst, dp);
    break;
  default:
    for (int y = 0; y < lh; ++y) {
      std::memcpy(dst + static_cast<size_t>(y) * dp, src + static_cast<size_t>(y) * lw,
                  static_cast<size_t>(lw) * sizeof(u32));
    }
  }
}

void Display::output_size(int& w, int& h) const {
  out_size(w, h);
  if (rotated()) {
    std::swap(w, h);
  }
}

namespace {
// The same DS_VERBOSE gate as main.cpp's VLOG.
bool verbose() {
  static const bool v = std::getenv("DS_VERBOSE") != nullptr;
  return v;
}

// RG DS: SDL KMSDRM's page flips, read by KmsFlips (one per process: every
// window shares SDL's DRM fd). Null on other drivers, with
// SDL_VIDEO_DOUBLE_BUFFER (SDL then waits for each flip inside the swap), or
// with DS_KMS_FLIPS=0. Checked against SDL 2.32's KMSDRM swap.
KmsFlips* kms_flips(SDL_Window* win) {
  static std::unique_ptr<KmsFlips> flips;
  static bool tried = false;
  if (tried) {
    return flips.get();
  }
  tried = true;
  const char* vd = SDL_GetCurrentVideoDriver();
  const char* off = std::getenv("DS_KMS_FLIPS");
  SDL_version v{};
  SDL_GetVersion(&v);
  if (!vd || std::strcmp(vd, "KMSDRM") != 0 || (off && std::atoi(off) == 0) || v.major != 2 || v.minor < 26 ||
      SDL_GetHintBoolean(SDL_HINT_VIDEO_DOUBLE_BUFFER, SDL_FALSE)) {
    return nullptr;
  }
  const int fd = sdl_drm_fd(win);
  if (fd >= 0) {
    flips = std::make_unique<KmsFlips>(fd);
  }
  return flips.get();
}
} // namespace

double Display::dominant_ratio() const {
  if (layout_.mode != Mode::DominantV && layout_.mode != Mode::DominantH) {
    return 1.0;
  }
  if (!layout_.dominant_auto) {
    return layout_.dominant;
  }
  const int p = layout_.primary, q = 1 - p;
  return views_[p].rect.w > 0 ? static_cast<double>(views_[q].rect.w) / views_[p].rect.w : layout_.dominant_min;
}

bool Display::open(const char* title, int scale, bool fullscreen, bool linear, bool vsync, const Layout& layout_mode,
                   int only_screen, int display_index) {
  sync();
  layout_ = layout_mode;
  only_screen_ = only_screen;
  upper_panel_ = only_screen == 0;
  display_index_ = display_index;
  nviews_ = only_screen_ >= 0 ? 1 : SCREENS;
  sink_ = Sink::Count;
  const bool panel = only_screen_ < 0 && (panel_ == Sink::Disp || panel_ == Sink::Fbdev);
  int w = 0, h = 0;
  if (only_screen_ >= 0) {
    w = static_cast<int>(SCREEN_W) * scale;
    h = static_cast<int>(SCREEN_H) * scale;
  } else {
    natural_size(layout_, scale, w, h);
  }
  int rot = rot_wanted_;
  if (!rot) {
    if (const char* r = std::getenv("DS_ROTATE")) {
      rot = std::atoi(r);
    }
  }
  rot = ((rot % 360) + 360) % 360;
  if (rot != 0 && rot != 90 && rot != 180 && rot != 270) {
    std::fprintf(stderr, "video: rotation %d not supported; 0\n", rot);
    rot = 0;
  }
  if ((rot == 90 || rot == 270) && !panel) {
    std::swap(w, h);
  }
  const u32 flags =
      static_cast<u32>(SDL_WINDOW_RESIZABLE) | (fullscreen ? static_cast<u32>(SDL_WINDOW_FULLSCREEN_DESKTOP) : 0u);
  win_ = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED_DISPLAY(display_index),
                          SDL_WINDOWPOS_CENTERED_DISPLAY(display_index), w, h, flags);
  if (!win_) {
    std::fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
    return false;
  }
  fullscreen_ = fullscreen;
  rot_ = 0;

  if (panel && panel_ == Sink::Disp && open_disp(linear, vsync, rot)) {
    sink_ = Sink::Disp;
    return true;
  }
  if (panel && panel_ == Sink::Fbdev) {
    if (open_fbdev(vsync, rot)) {
      sink_ = Sink::Fbdev;
      return true;
    }
    std::fprintf(stderr, "video.sink: /dev/fb0 not usable; using SDL\n");
  }

  const char* vd = SDL_GetCurrentVideoDriver();
  auto env = [](const char* k) {
    const char* e = std::getenv(k);
    return std::string(e ? e : "");
  };
  const frontend::WindowPlan plan =
      frontend::plan_window({want_, vd ? vd : "", env("DS_DMABUF"), env("DS_SCANLINE_SCALE")});
  for (const Sink s : plan.order) {
    bool ok = false;
    switch (s) {
    case Sink::Kms:
      ok = open_kms(rot);
      break;
    case Sink::Dmabuf:
      ok = open_dmabuf(rot);
      break;
    case Sink::Surface:
      ok = open_surface(rot);
      break;
    case Sink::Renderer:
      ok = open_renderer(linear, vsync, rot);
      break;
    default:
      break;
    }
    if (ok) {
      sink_ = s;
      return true;
    }
    if (plan.required && (s == Sink::Kms || s == Sink::Dmabuf)) {
      std::fprintf(stderr, "DS_DMABUF=1 but the %s sink failed\n", frontend::sink_name(s));
      return false;
    }
    if (s == Sink::Renderer) {
      return false;
    }
  }
  return false;
}

// Display engine: hardware scales a DS-resolution canvas, so there is no
// renderer/scaling here; views are laid out on the canvas and draw() draws
// into the layer's source.
bool Display::open_disp(bool linear, bool vsync, int rot) {
  if (!DispOut::available()) {
    return false;
  }
  auto d = std::make_unique<DispOut>();
  d->set_grid(disp_grid_);
  d->set_overlay(true); // menu/OSD panel pixels: the only place on this chip to get them
  d->set_nearest(!linear);
  d->set_integer_scale(static_cast<int>(int_scale_));
  if (!d->open(rot, vsync)) {
    return false;
  }
  disp_ = std::move(d);
  layout();
  if (chunky_) {
    build_source_scale();
  }
  std::fprintf(stderr, "video: display-engine scaler (%s), rot %d, layout %s, %s driver, vsync %s%s%s\n",
               disp_->nearest() ? "nearest" : "driver filter", rot, mode_name(layout_.mode),
               SDL_GetCurrentVideoDriver(), vsync ? "on" : "off",
               !chunky_               ? ""
               : disp_->divisor() > 1 ? ", chunky in the scaler"
                                      : ", chunky at source",
               disp_->grid()                ? ", grid layer"
               : disp_->overlay_available() ? ", overlay layer"
                                            : "");
  return true;
}

// fbdev: scanline path straight into fb0's buffers, for SDL2 builds whose
// only driver is Mali EGL over fbdev (H700 handhelds under BaseOS).
bool Display::open_fbdev(bool vsync, int rot) {
  auto fo = std::make_unique<FbdevOut>();
  if (!fo->open(win_, vsync)) {
    return false;
  }
  out_ = std::move(fo);
  scaled_ = true;
  rot_ = rot;
  layout();
  build_scale();
  std::fprintf(stderr, "video: fbdev scanout %dx%d, %s driver, scanline scaling, rot %d, vsync %s\n", out_->width(),
               out_->height(), SDL_GetCurrentVideoDriver(), rot_, vsync ? "on" : "off");
  return true;
}

// KMS page flips. Tried before any window surface is asked for: on KMSDRM
// SDL_GetWindowSurface *succeeds* by quietly building a GLES renderer.
bool Display::open_kms(int rot) {
  scaled_ = true;
  rot_ = rot;
  int ow = 0, oh = 0;
  SDL_GetWindowSize(win_, &ow, &oh);
  auto dr = std::make_unique<DrmOut>();
  if (gpu_wanted_) {
    dr->set_bufs(DrmOut::DEFAULT_BUFS + 1);
  }
  if (!dr->open(win_, ow, oh, display_index_)) {
    scaled_ = false;
    rot_ = 0;
    return false;
  }
  out_ = std::move(dr);
  layout();
  build_scale();
  if (try_gpu_present()) {
    return true;
  }
  std::fprintf(stderr, "video: kms scanout, %s driver, scanline scaling, rot %d\n", SDL_GetCurrentVideoDriver(), rot_);
  return true;
}

// The scanline path's pixels in a CMA dma-buf instead of the shm surface.
// Needs the window surface first (the size it's configured at), and falls
// back to it if the dma-buf is lost later.
bool Display::open_dmabuf(int rot) {
  if (!open_surface_scaling(rot)) {
    return false;
  }
  int ow = 0, oh = 0;
  output_size(ow, oh); // the presented size, whatever the rotation
  auto dm = std::make_unique<DmabufOut>();
  if (gpu_wanted_) {
    dm->set_bufs(DmabufOut::DEFAULT_BUFS + 1);
  }
  if (!dm->open(win_, ow, oh, only_screen_ >= 0 ? display_index_ : -1)) {
    return false;
  }
  out_ = std::move(dm);
  SDL_GetWindowSize(win_, &open_w_, &open_h_);
  if (try_gpu_present()) {
    return true;
  }
  std::fprintf(stderr, "video: dmabuf, %s driver, scanline scaling, rot %d\n", SDL_GetCurrentVideoDriver(), rot_);
  return true;
}

bool Display::open_surface(int rot) {
  if (!open_surface_scaling(rot)) {
    return false;
  }
  std::fprintf(stderr, "video: window surface, %s driver, scanline scaling, rot %d\n", SDL_GetCurrentVideoDriver(),
               rot_);
  return true;
}

// Per-scanline scaling into SDL's window surface: the scaling tables built
// for it, or false (and nothing kept) where it has no usable surface.
bool Display::open_surface_scaling(int rot) {
  scaled_ = true;
  rot_ = rot;
  if (!SDL_GetWindowSurface(win_)) {
    std::fprintf(stderr, "window surface unavailable (%s)\n", SDL_GetError());
    scaled_ = false;
    rot_ = 0;
    return false;
  }
  layout();
  build_scale();
  if (!scaled_) {
    rot_ = 0;
    return false;
  }
  return true;
}

// SDL_Renderer: reached where no sink above applies (X11,
// DS_SCANLINE_SCALE=0, video.sink = renderer). GPU renderer tried first,
// software if it can't be created.
bool Display::open_renderer(bool linear, bool vsync, int rot) {
  scaled_ = false;
  rot_ = 0;
  if (rot) {
    std::fprintf(stderr, "video: rotation %d is not applied on the renderer path\n", rot);
  }
  const u32 vflag = vsync ? static_cast<u32>(SDL_RENDERER_PRESENTVSYNC) : 0u;
  ren_ = SDL_CreateRenderer(win_, -1, static_cast<u32>(SDL_RENDERER_ACCELERATED) | vflag);
  if (!ren_) {
    std::fprintf(stderr, "accelerated renderer unavailable (%s); falling back to software\n", SDL_GetError());
    ren_ = SDL_CreateRenderer(win_, -1, static_cast<u32>(SDL_RENDERER_SOFTWARE) | vflag);
  }
  if (!ren_) {
    std::fprintf(stderr, "SDL_CreateRenderer: %s\n", SDL_GetError());
    return false;
  }
  if (KmsFlips* f = kms_flips(win_)) {
    flip_slot_ = f->add();
    if (flip_slot_ >= 0) {
      flips_ = f;
    }
  }

  SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, linear ? "linear" : "nearest");
  for (int i = 0; i < SCREENS; ++i) {
    // The core's framebuffers are 0xAARRGGBB words: ARGB8888.
    tex_[i] = SDL_CreateTexture(ren_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, static_cast<int>(SCREEN_W),
                                static_cast<int>(SCREEN_H));
    if (!tex_[i]) {
      std::fprintf(stderr, "SDL_CreateTexture: %s\n", SDL_GetError());
      return false;
    }
    texture_width_[i] = SCREEN_W;
    texture_height_[i] = SCREEN_H;
  }
  layout();

  SDL_RendererInfo info;
  if (SDL_GetRendererInfo(ren_, &info) == 0) {
    // Which panel a window landed on: KMSDRM orders displays by connector.
    const int shown = SDL_GetWindowDisplayIndex(win_);
    const char* panel = shown >= 0 ? SDL_GetDisplayName(shown) : nullptr;
    std::fprintf(stderr, "video: %s renderer, %s driver, vsync %s, display %d (%s)\n", info.name,
                 SDL_GetCurrentVideoDriver(), (info.flags & SDL_RENDERER_PRESENTVSYNC) ? "on" : "off", shown,
                 panel ? panel : "unnamed");
  }

  // Which GL stack actually drives the window (Mesa/panfrost vs a vendor blob) varies; name it.
  using GetString = const unsigned char* (*)(unsigned);
  if (auto gl_get_string = reinterpret_cast<GetString>(SDL_GL_GetProcAddress("glGetString"))) {
    const unsigned char* rend = gl_get_string(0x1F01); // GL_RENDERER
    const unsigned char* ver = gl_get_string(0x1F02);  // GL_VERSION
    if (rend) {
      std::fprintf(stderr, "gl: %s | %s\n", rend, ver ? reinterpret_cast<const char*>(ver) : "?");
    }
  }
  return true;
}

void Display::close() {
  sync();
  if (direct_frames_) {
    const double k = 1.0 / (static_cast<double>(direct_frames_) * 1e6);
    std::fprintf(
        stderr,
        "direct present (%s): %llu frames, compose %.3f ms mean, hook %.3f, buffer wait %.3f, copy %.3f, flip %.3f\n",
        win_ ? SDL_GetWindowTitle(win_) : "?", static_cast<unsigned long long>(direct_frames_),
        static_cast<double>(direct_compose_ns_) * k, static_cast<double>(direct_hook_ns_) * k,
        static_cast<double>(direct_begin_ns_) * k, static_cast<double>(direct_copy_ns_) * k,
        static_cast<double>(direct_flip_ns_) * k);
    direct_frames_ = 0;
  }
  if (prof_frames_) {
    std::fprintf(
        stderr,
        "present profile (%s): %llu frames, upload %.3f ms mean, upload+draw %.3f ms mean, finish %.3f ms mean, present %.3f ms mean, %.3f ms max, %llu textures recreated\n",
        win_ ? SDL_GetWindowTitle(win_) : "?", static_cast<unsigned long long>(prof_frames_),
        static_cast<double>(prof_upload_ns_) / 1e6 / static_cast<double>(prof_frames_),
        static_cast<double>(prof_draw_ns_) / 1e6 / static_cast<double>(prof_frames_),
        static_cast<double>(prof_finish_ns_) / 1e6 / static_cast<double>(prof_frames_),
        static_cast<double>(prof_swap_ns_) / 1e6 / static_cast<double>(prof_frames_),
        static_cast<double>(prof_swap_max_ns_) / 1e6, static_cast<unsigned long long>(prof_recreated_));
  }
  // Take the GL context back from the present thread before SDL frees the
  // renderer's textures and context here, once the last page flip is done
  // (SDL tears the window down without waiting for it).
  if (ren_async_) {
    SDL_Window* w = win_;
    KmsFlips* f = flips_;
    const int slot = flip_slot_;
    PresentThread& pt = PresentThread::get(lane_);
    pt.wait(pt.post([w, f, slot] {
      if (f) {
        f->before(slot);
      }
      SDL_GL_MakeCurrent(w, nullptr);
    }));
    ren_async_ = false;
    lane_ = 0;
  } else if (flips_) {
    flips_->before(flip_slot_);
  }
  if (dropped_) {
    std::fprintf(stderr, "video: %s: %llu of %llu frames not presented (its present thread was still busy)\n",
                 win_ ? SDL_GetWindowTitle(win_) : "?", static_cast<unsigned long long>(dropped_),
                 static_cast<unsigned long long>(frames_));
  }
  frames_ = dropped_ = 0;
  if (flips_) {
    flips_->report(flip_slot_, win_ ? SDL_GetWindowTitle(win_) : "?", stderr);
    flips_->remove(flip_slot_);
    flips_ = nullptr;
    flip_slot_ = -1;
  }
  if (disp_) {
    disp_->close();
    disp_.reset();
  }
  gpu_.reset(); // flushes what it has in flight
  if (out_) {
    out_->close();
    out_.reset();
  }
  frame_px_ = nullptr;
  surf_ = nullptr; // owned by SDL, freed with the window
  for (auto*& t : tex_) {
    if (t) {
      SDL_DestroyTexture(t);
    }
    t = nullptr;
  }
  for (auto*& t : rules_tex_) {
    if (t) {
      SDL_DestroyTexture(t);
    }
    t = nullptr;
  }
  if (ren_) {
    SDL_DestroyRenderer(ren_);
    ren_ = nullptr;
  }
  if (win_) {
    SDL_DestroyWindow(win_);
    win_ = nullptr;
  }
}

// Screen rects for the current mode: aspect preserved, centred.
void Display::layout() {
  if (disp_) {
    int cw = 0, ch = 0;
    natural_size(layout_, 1.0, cw, ch);
    disp_->set_canvas(cw, ch);
  }
  int w = 0, h = 0;
  if (!out_size(w, h)) {
    return;
  }
  if (only_screen_ >= 0) {
    // Reading a manual: both screens stacked and centred, as large as the panel takes them (no integer snap,
    // which would leave the RG DS's 480 lines at 1x).
    if (reading_ == Reading::Pair) {
      place(Layout{}, w, h, views_, IntScale::Off);
      return;
    }
    views_[0] = frontend::place_single(only_screen_, w, h, int_scale_, upper_panel_);
    if (reading_ == Reading::Blank) {
      views_[0].shown = false;
    }
    return;
  }
  place(layout_, w, h, views_, int_scale_);
  if (verbose()) {
    for (int i = 0; i < nviews_; ++i) {
      std::fprintf(stderr, "video: view %d screen %d at %d,%d %dx%d%s (%dx%d, integer %s%s)\n", i, views_[i].screen,
                   views_[i].rect.x, views_[i].rect.y, views_[i].rect.w, views_[i].rect.h,
                   views_[i].shown ? "" : " hidden", w, h, int_scale_name(int_scale_),
                   layout_.dominant_auto && (layout_.mode == Mode::DominantV || layout_.mode == Mode::DominantH)
                       ? ", dominant auto"
                       : "");
    }
  }
  if (disp_) {
    for (int i = 0; i < nviews_; ++i) {
      disp_->set_view(i, views_[i].rect.x, views_[i].rect.y, views_[i].rect.w, views_[i].rect.h, views_[i].shown);
    }
  }
}

bool Display::try_gpu_present() {
  if (!gpu_wanted_ || !out_) {
    return false;
  }
  std::string why;
  if (gpu_mode_ != GpuPresentMode::Vulkan) {
    gpu_ = open_rga_presenter(*out_, &why);
  }
  if (!gpu_ && gpu_mode_ != GpuPresentMode::Rga) {
    std::string why2;
    gpu_ = open_vk_import_presenter(*out_, &why2);
    if (!gpu_) {
      why = gpu_mode_ == GpuPresentMode::Vulkan ? why2 : why + "; " + why2;
    }
  }
  if (!gpu_) {
    std::fprintf(stderr, "video.gpu_present: %s; scanline scaling instead\n", why.c_str());
    return false;
  }
  scaled_ = false;
  layout();
  std::fprintf(stderr, "video: %s, %s driver, rot %d\n", gpu_->name().c_str(), SDL_GetCurrentVideoDriver(), rot_);
  return true;
}

bool Display::settle_step(const u32* const blank[SCREENS]) {
  sync();
  if (!out_ || !fullscreen_) {
    return true;
  }
  // Target: the output's size. Unknown -> nothing to wait for.
  SDL_DisplayMode m{};
  const int di = only_screen_ >= 0 ? display_index_ : SDL_GetWindowDisplayIndex(win_);
  if (di < 0 || SDL_GetDesktopDisplayMode(di, &m) != 0 || m.w <= 0 || m.h <= 0) {
    return true;
  }
  SDL_PumpEvents();
  int w = 0, h = 0;
  SDL_GetWindowSize(win_, &w, &h);
  // Commit a frame: the surface maps on its first buffer, and the compositor
  // sends the fullscreen configure after that. Drawing at the new size is
  // what makes the buffers follow it.
  if (gpu_) {
    draw_gpu(blank);
  } else {
    Target t[SCREENS] = {};
    if (begin_frame(t)) {
      present();
    }
  }
  const bool done = (w == m.w && h == m.h) || (w == m.h && h == m.w); // a rotated output reports either way
  if (done && verbose() && (w != open_w_ || h != open_h_)) {
    std::fprintf(stderr, "video: settled at %dx%d (opened %dx%d) at %u ms\n", w, h, open_w_, open_h_, SDL_GetTicks());
  }
  return done;
}

bool Display::drop_gpu_present(const char* why) {
  sync();
  if (!gpu_) {
    return false;
  }
  std::fprintf(stderr, "video: GPU present %s; scanline scaling from here\n", why);
  gpu_.reset();
  scaled_ = true;
  margins_dirty_ = true;
  layout();
  build_scale();
  return true;
}

void Display::sync() const {
  if (!job_) {
    return;
  }
  PresentThread::get(lane_).wait(job_);
  job_ = 0;
}

void Display::move_lane(int lane) {
  sync();
  // EGL lets one thread hold a context at a time: the old lane lets go of
  // it, and the new one takes it at its first draw.
  SDL_Window* w = win_;
  PresentThread& from = PresentThread::get(lane_);
  from.wait(from.post([w] { SDL_GL_MakeCurrent(w, nullptr); }));
  lane_ = lane;
}

bool Display::prepare_gpu(GpuFrame& f) {
  int w = 0, h = 0;
  SDL_GetWindowSize(win_, &w, &h);
  switch (gpu_->fit(win_, w, h)) {
  case FramePresenter::Fit::Lost:
    // The sink may be closed now; begin_frame() reopens it or falls back
    // to the window surface.
    drop_gpu_present("lost on resize");
    return false; // this frame is dropped; the next takes begin_frame()
  case FramePresenter::Fit::Changed:
    layout();
    break;
  case FramePresenter::Fit::Same:
    break;
  }
  FramePresenter::Params& p = f.params;
  out_size(p.lw, p.lh);
  for (int i = 0; i < nviews_; ++i) {
    f.v[i] = FramePresenter::View{views_[i].screen, views_[i].rect, views_[i].shown, !views_[i].direct,
                                  grid_on(views_[i].screen)};
  }
  f.n = nviews_;
  p.rot = rot_;
  p.inset_alpha = inset_alpha_;
  p.drawn = frontend::Rect{canvas_drawn_.x, canvas_drawn_.y, canvas_drawn_.w, canvas_drawn_.h};
  p.grid = grid_strength_ > 0.0 ? static_cast<u32>(std::lround((1.0 - grid_strength_) * 256.0)) : 256u;
  canvas_drawn_ = SDL_Rect{0, 0, 0, 0};
  f.p = gpu_.get();
  return true;
}

void Display::draw_gpu(const u32* const fb[SCREENS]) {
  GpuFrame f;
  if (prepare_gpu(f)) {
    f.p->present(fb, f.v, f.n, f.params);
  }
}

void Display::draw_async(Display* const ds[], int n, const u32* const fb[SCREENS]) {
  // One copy of the frame for every window: the core writes the next frame
  // into fb while the present thread reads this one. Reused once the job
  // that read it is done.
  static std::vector<u32> stage[SCREENS];
  static u64 stage_job = 0;
  // A frame reaches the sink at the next present, when its fence has long
  // signalled: on the Mali-G52 a present's compute takes ~5 ms from submit
  // to fence, so retiring it straight away holds the job that long per
  // window. DS_PRESENT_RETIRE=1 does so anyway (a frame less latency).
  static const bool retire = std::getenv("DS_PRESENT_RETIRE") != nullptr;
  GpuFrame frames[2];
  Display* owners[2] = {};
  int nf = 0;
  for (int i = 0; i < n && i < 2; ++i) {
    Display& d = *ds[i];
    d.sync();
    if (!d.gpu_) {
      d.draw(fb);
      continue;
    }
    if (d.prepare_gpu(frames[nf])) {
      owners[nf++] = &d;
    }
  }
  if (!nf) {
    return;
  }
  PresentThread& pt = PresentThread::get();
  pt.wait(stage_job);
  for (int s = 0; s < SCREENS; ++s) {
    stage[s].resize(static_cast<size_t>(SCREEN_W) * SCREEN_H);
    std::memcpy(stage[s].data(), fb[s], stage[s].size() * sizeof(u32));
  }
  stage_job = pt.post([frames, nf] {
    const u32* const sfb[SCREENS] = {stage[0].data(), stage[1].data()};
    for (int k = 0; k < nf; ++k) {
      const GpuFrame& f = frames[k];
      f.p->present(sfb, f.v, f.n, f.params);
      if (retire) {
        f.p->retire();
      }
    }
  });
  for (int k = 0; k < nf; ++k) {
    owners[k]->job_ = stage_job;
  }
}

bool Display::draw_renderer_async(Display* const ds[], int n, const u32* const fb[SCREENS], u32 width, u32 height,
                                  const bool* enhanced) {
  for (int i = 0; i < n; ++i) {
    if (!ds[i]->ren_ || ds[i]->gpu_ || ds[i]->disp_) {
      return false;
    }
  }
  // On KMSDRM the two windows present on two lanes once KmsFlips tracks both
  // windows' flips: each swap waits for its own panel's flip there, and on
  // one thread the second panel's wait queued behind the first's.
  // DS_PRESENT_LANES=1 keeps one lane; =2 splits on other drivers too (a
  // test aid: none of them shares a flip wait between windows).
  static const int lanes = [] {
    const char* e = std::getenv("DS_PRESENT_LANES");
    return e ? std::atoi(e) : 0;
  }();
  static const bool kms = [] {
    const char* vd = SDL_GetCurrentVideoDriver();
    return vd && std::strcmp(vd, "KMSDRM") == 0;
  }();
  // KMSDRM: a frame whose lane is still busy with older ones is not
  // presented there (its windows keep the older picture), so emulation and
  // audio never wait on a page flip. Elsewhere the emulation thread waits,
  // as before. DS_PRESENT_DROP=0/1 overrides.
  static const bool drop = [] {
    const char* e = std::getenv("DS_PRESENT_DROP");
    return e ? std::atoi(e) != 0 : kms;
  }();
  // Staged copies of the screens, per lane, reused once the job that read
  // them is done. Two sets let one frame queue behind the one presenting
  // (DS_PRESENT_QUEUE=1/2; two by default when dropping).
  static const int depth = [] {
    const char* e = std::getenv("DS_PRESENT_QUEUE");
    return e ? (std::atoi(e) >= 2 ? 2 : 1) : drop ? 2 : 1;
  }();
  bool split = n == 2 && lanes != 1;
  if (!(lanes == 2 && !kms)) {
    for (int i = 0; i < n && split; ++i) {
      split = ds[i]->flips_ && ds[i]->flips_->ready(ds[i]->flip_slot_);
    }
  }
  for (int i = 0; i < n; ++i) {
    Display& d = *ds[i];
    const int lane = split ? i : 0;
    if (!d.ren_async_) {
      d.sync();
      // The main thread made the context current at open(); EGL lets one
      // thread hold it at a time, so hand it over once.
      SDL_GL_MakeCurrent(d.win_, nullptr);
      d.ren_async_ = true;
      d.lane_ = lane;
    } else if (d.lane_ != lane) {
      d.move_lane(lane);
    }
  }
  static bool was_split = false;
  if (split != was_split) {
    was_split = split;
    std::fprintf(stderr, "video: the windows present on %s\n", split ? "two threads" : "one thread");
  }

  struct LaneStage {
    std::vector<u32> px[2][SCREENS], rules[2][SCREENS];
    u64 job[2] = {};
    int set = 0;
  };

  static LaneStage stage[PresentThread::LANES];
  bool flags[SCREENS];
  u32 sizes[SCREENS];
  for (int s = 0; s < SCREENS; ++s) {
    flags[s] = !enhanced || enhanced[s];
    sizes[s] = flags[s] ? width * height : SCREEN_W * SCREEN_H;
  }
  for (int l = 0; l < (split ? n : 1); ++l) {
    LaneStage& ls = stage[l];
    PresentThread& pt = PresentThread::get(l);
    Display* owners[2] = {split ? ds[l] : ds[0], split || n < 2 ? nullptr : ds[1]};
    const int m = owners[1] ? 2 : 1;
    for (int k = 0; k < m; ++k) {
      ++owners[k]->frames_;
    }
    const int next = (ls.set + 1) % depth;
    if (!pt.done(ls.job[next])) {
      if (drop) {
        for (int k = 0; k < m; ++k) {
          ++owners[k]->dropped_;
        }
        continue;
      }
      const auto tw = std::chrono::steady_clock::now();
      pt.wait(ls.job[next]);
      lane_wait_ns_ += static_cast<u64>((std::chrono::steady_clock::now() - tw).count());
    }
    ls.set = next;
    // Only the screens this lane's windows show.
    bool shown[SCREENS] = {};
    for (int k = 0; k < m; ++k) {
      for (int i = 0; i < owners[k]->nviews_; ++i) {
        if (owners[k]->views_[i].shown) {
          shown[owners[k]->views_[i].screen] = true;
        }
      }
    }
    std::vector<u32>* const st = ls.px[next];
    std::vector<u32>* const sr = ls.rules[next];
    const u32* rules[SCREENS] = {nullptr, nullptr};
    for (int s = 0; s < SCREENS; ++s) {
      if (!shown[s]) {
        continue;
      }
      st[s].resize(sizes[s]);
      std::memcpy(st[s].data(), fb[s], static_cast<size_t>(sizes[s]) * sizeof(u32));
      if (hd_rules_next_[s]) {
        sr[s].resize(rgds::Hd2DRules::words);
        rgds::Hd2DRules::pack(hd_native_next_[s], hd_rules_next_[s], sr[s].data());
        rules[s] = sr[s].data();
      }
    }
    const int tags[2] = {owners[0]->present_tag_, owners[1] ? owners[1]->present_tag_ : 0};
    ls.job[next] = pt.post([st, width, height, f0 = flags[0], f1 = flags[1], owners, m, t0 = tags[0], t1 = tags[1],
                            r0 = rules[0], r1 = rules[1]] {
      const u32* const sfb[SCREENS] = {st[0].data(), st[1].data()};
      const bool on[SCREENS] = {f0, f1};
      for (int k = 0; k < m; ++k) {
        owners[k]->tag_in_flight_ = k ? t1 : t0;
        owners[k]->hd_rules_in_flight_[0] = r0;
        owners[k]->hd_rules_in_flight_[1] = r1;
        owners[k]->draw_renderer(sfb, width, height, on);
      }
    });
    for (int k = 0; k < m; ++k) {
      owners[k]->job_ = ls.job[next];
    }
  }
  return true;
}

void Display::draw(const u32* const fb[SCREENS], u32 width, u32 height, const bool* enhanced) {
  sync();
  tag_in_flight_ = present_tag_;
  for (int s = 0; s < SCREENS; ++s) {
    hd_rules_in_flight_[s] = nullptr;
    if (hd_rules_next_[s]) {
      hd_packed_[s].resize(rgds::Hd2DRules::words);
      rgds::Hd2DRules::pack(hd_native_next_[s], hd_rules_next_[s], hd_packed_[s].data());
      hd_rules_in_flight_[s] = hd_packed_[s].data();
    }
  }
  draw_renderer(fb, width, height, enhanced);
}

// HD: the frame's rules for `screen` into its rules texture, paired with the screen's texture in the RG DS bridge
// (rgds_hd_picture); without rules the pair is dropped and the bridge computes them on the GPU.
void Display::hd_rules_upload(int screen) {
  using Pair = void (*)(SDL_Texture*, SDL_Texture*);
  static const Pair pair = reinterpret_cast<Pair>(::dlsym(RTLD_DEFAULT, "rgds_hd_picture"));
  if (!pair || !tex_[screen]) {
    return;
  }
  const u32* rules = hd_rules_in_flight_[screen];
  if (!rules) {
    if (rules_paired_[screen]) {
      pair(tex_[screen], nullptr);
    }
    rules_paired_[screen] = false;
    return;
  }
  if (!rules_tex_[screen]) {
    rules_tex_[screen] = SDL_CreateTexture(ren_, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, int(SCREEN_W),
                                           int(SCREEN_H) * 2);
    if (!rules_tex_[screen]) {
      return; // read nearest: the bridge sets that on its GL texture
    }
  }
  SDL_UpdateTexture(rules_tex_[screen], nullptr, rules, int(SCREEN_W) * 4);
  pair(tex_[screen], rules_tex_[screen]); // every frame: the screen texture may have been recreated
  rules_paired_[screen] = true;
}

// An idle lane can send the enhanced snapshot straight to an available
// KMS buffer. The copier writes tightly packed rows, so padded buffers
// and views needing any further composition keep private staging.
u32* Display::try_snapshot_buffer(const bool* sized, u32 width, u32 height) {
  static const bool stage = std::getenv("DS_STAGE_ENHANCED") || std::getenv("DS_SCANOUT_CANVAS");
  if (stage || nviews_ != 1 || reading_ != Reading::Off || rot_ || ScreenFilter::selected()) {
    return nullptr;
  }
  const View& v = views_[0];
  const int w = scaled_w_, h = scaled_h_;
  if (!sized[v.screen] || !v.shown || !v.direct || v.rect.x || v.rect.y || v.rect.w != w || v.rect.h != h ||
      w != static_cast<int>(width) || h != static_cast<int>(height)) {
    return nullptr;
  }
  auto* drm = dynamic_cast<DrmOut*>(out_.get());
  if (!drm || drm->width() != w || drm->height() != h || drm->stride() != w) {
    return nullptr;
  }
  int ww = 0, wh = 0;
  SDL_GetWindowSize(win_, &ww, &wh);
  return ww == drm->panel_width() && wh == drm->panel_height() ? drm->try_begin_frame() : nullptr;
}

bool Display::draw_scanout_async(Display* const ds[], int n, const u32* const fb[SCREENS], u32 width, u32 height,
                                 const bool* enhanced) {
  for (int i = 0; i < n; ++i) {
    if (!ds[i]->scanout_direct()) {
      return false;
    }
  }
  // A GPU presenter still laying out 1x frames on this tier hands over: from
  // here the CPU writes the tier's buffers (its tables come with scaled_).
  for (int i = 0; i < n; ++i) {
    if (ds[i]->gpu_) {
      ds[i]->drop_gpu_present("handed over to the direct present");
    }
  }
  for (int i = 0; i < n; ++i) {
    if (!ds[i]->scaled_) {
      return false;
    }
  }
  static const int lanes = [] {
    const char* e = std::getenv("DS_PRESENT_LANES");
    return e ? std::atoi(e) : 0;
  }();
  static const bool kms = [] {
    const char* vd = SDL_GetCurrentVideoDriver();
    return vd && std::strcmp(vd, "KMSDRM") == 0;
  }();
  static const bool drop = [] {
    const char* e = std::getenv("DS_PRESENT_DROP");
    return e ? std::atoi(e) != 0 : kms;
  }();
  static const int depth = [] {
    const char* e = std::getenv("DS_PRESENT_QUEUE");
    return e ? (std::atoi(e) >= 2 ? 2 : 1) : drop ? 2 : 1;
  }();
  // Two lanes on KMSDRM only: each panel's DrmOut waits for its own flip, and
  // the tier serialises the two threads on the fd they share. A Wayland
  // dmabuf tier's event queue is not for two threads.
  const bool split = n == 2 && lanes != 1 && kms;
  for (int i = 0; i < n; ++i) {
    Display& d = *ds[i];
    const int lane = split ? i : 0;
    if (d.lane_ != lane) {
      d.sync();
      d.lane_ = lane;
    }
    d.display_shown_ = SDL_GetWindowDisplayIndex(d.win_);
  }
  static bool was_split = false;
  if (split != was_split) {
    was_split = split;
    std::fprintf(stderr, "video: the windows present on %s\n", split ? "two threads" : "one thread");
  }
  // DS_KMS_SCALE=0 keeps the CPU's scanline scaling. Otherwise a window that
  // shows one enhanced screen hands the tier the frame's own size: VOP2 then
  // scales it onto the panel (filtered), and the present thread copies the
  // frame instead of resampling it into a panel-sized canvas. Decided here
  // on the emulation thread, with the lane idle, since the canvas, the views
  // and the tables change with it.
  static const bool kms_scale = [] {
    const char* e = std::getenv("DS_KMS_SCALE");
    return !e || std::atoi(e) != 0;
  }();
  for (int i = 0; i < n; ++i) {
    Display& d = *ds[i];
    if (!kms || !kms_scale || d.rot_ != 0 || d.only_screen_ < 0) {
      continue;
    }
    // Reading a manual shows two screens or none: the panel's own canvas.
    const bool enh = d.reading_ == Reading::Off && (!enhanced || enhanced[d.only_screen_]);
    const int want_w = enh ? static_cast<int>(width) : 0, want_h = enh ? static_cast<int>(height) : 0;
    const bool want = want_w > 0 && (want_w != d.out_->panel_width() || want_h != d.out_->panel_height());
    const int have_w = d.out_->scales() ? d.out_->width() : 0, have_h = d.out_->scales() ? d.out_->height() : 0;
    if ((want ? want_w : 0) == have_w && (want ? want_h : 0) == have_h) {
      continue;
    }
    d.sync();
    if (!d.out_->set_source(want ? want_w : 0, want ? want_h : 0)) {
      continue;
    }
    d.direct_lost_ = false;
    // Derive the scanline runs from the new view. On the Plus a return
    // from enhanced to native otherwise fills only 640 of 1024 columns.
    d.layout();
    d.build_scale();
    if (verbose() && d.reading_ == Reading::Off) {
      const View& view = d.views_[0];
      std::fprintf(stderr, "video: display %d canvas %dx%d, view %dx%d, scaled row %u pixels\n", d.display_shown_,
                   d.scaled_w_, d.scaled_h_, view.rect.w, view.rect.h, unsigned(d.xrun_[view.screen][SCREEN_W]));
    }
  }

  struct LaneStage {
    std::vector<u32> px[2][SCREENS];
    u64 job[2] = {};
    int set = 0;
  };

  static LaneStage stage[PresentThread::LANES];
  bool sized[SCREENS];
  u32 sizes[SCREENS];
  for (int s = 0; s < SCREENS; ++s) {
    sized[s] = !enhanced || enhanced[s];
    sizes[s] = sized[s] ? width * height : SCREEN_W * SCREEN_H;
  }
  for (int l = 0; l < (split ? n : 1); ++l) {
    LaneStage& ls = stage[l];
    PresentThread& pt = PresentThread::get(l);
    Display* owners[2] = {split ? ds[l] : ds[0], split || n < 2 ? nullptr : ds[1]};
    const int m = owners[1] ? 2 : 1;
    for (int k = 0; k < m; ++k) {
      ++owners[k]->frames_;
    }
    const int next = (ls.set + 1) % depth;
    if (!pt.done(ls.job[next])) {
      if (drop) {
        for (int k = 0; k < m; ++k) {
          ++owners[k]->dropped_;
        }
        continue;
      }
      const auto tw = std::chrono::steady_clock::now();
      pt.wait(ls.job[next]);
      lane_wait_ns_ += static_cast<u64>((std::chrono::steady_clock::now() - tw).count());
    }
    ls.set = next;
    bool shown[SCREENS] = {};
    for (int k = 0; k < m; ++k) {
      for (int i = 0; i < owners[k]->nviews_; ++i) {
        if (owners[k]->views_[i].shown) {
          shown[owners[k]->views_[i].screen] = true;
        }
      }
    }
    std::vector<u32>* const st = ls.px[next];
    u32* dst[SCREENS] = {};
    const u32* src[SCREENS] = {};
    for (int s = 0; s < SCREENS; ++s) {
      if (!shown[s]) {
        continue;
      }
      st[s].resize(sizes[s]);
      dst[s] = st[s].data();
      src[s] = fb[s];
    }
    u32* filled = nullptr;
    if (copier_ && kms && m == 1 && pt.done(owners[0]->job_)) {
      filled = owners[0]->try_snapshot_buffer(sized, width, height);
      if (filled) {
        dst[owners[0]->views_[0].screen] = filled;
      }
    }
    // RG DS: the core's copier takes an enhanced panel's copy off this (the emulation) thread; the present thread
    // waits for it below before drawing.
    u64 ticket = 0;
    if (copier_) {
      ticket = copier_->start(dst, src, sizes);
    } else {
      for (int s = 0; s < SCREENS; ++s) {
        if (src[s]) {
          std::memcpy(dst[s], src[s], static_cast<size_t>(sizes[s]) * sizeof(u32));
        }
      }
    }
    // The tag for the mailbox: bit 0 this frame started late, bit 1 the one
    // before did (the pacer's catch-up after a long frame spans two).
    int tags[2] = {0, 0};
    for (int k = 0; k < m; ++k) {
      tags[k] = owners[k]->present_tag_ | (owners[k]->prev_tag_ & 1 ? 2 : 0);
      owners[k]->prev_tag_ = owners[k]->present_tag_;
    }
    FrameCopier* const copier = copier_;
    ls.job[next] = pt.post([st, width, height, s0 = sized[0], s1 = sized[1], owners, m, t0 = tags[0], t1 = tags[1],
                            copier, ticket, filled] {
      if (copier) {
        copier->wait(ticket);
      }
      if (filled) {
        Display& d = *owners[0];
        // Complete the acquired buffer on its lane, even if settings
        // changed while the snapshot worker was running.
        if (static const bool profile = std::getenv("DS_PRESENT_PROFILE") != nullptr; profile) {
          ++d.direct_frames_;
        }
        d.canvas_sig_ = ~0ull;
        d.present_frame(filled, width, height, t0, -1, true);
        return;
      }
      u32* const sfb[SCREENS] = {st[0].data(), st[1].data()};
      const bool on[SCREENS] = {s0, s1};
      for (int k = 0; k < m; ++k) {
        owners[k]->draw_scanout(sfb, width, height, on, k ? t1 : t0, m == 1);
      }
    });
    for (int k = 0; k < m; ++k) {
      owners[k]->job_ = ls.job[next];
    }
  }
  return true;
}

// The present thread's half of draw_scanout_async: the views onto the canvas
// (an enhanced screen copied, a native one scaled by the scanline tables, an
// inset blended at its alpha), the bridge's hook, the tier's buffer, the flip.
void Display::draw_scanout(u32* const fb[SCREENS], u32 width, u32 height, const bool* sized, int tag, bool own) {
  if (!out_ || !scaled_) {
    return;
  }
  // DS_PRESENT_PROFILE=1: compose, hook, buffer wait and copy per frame, at close.
  static const bool profile = std::getenv("DS_PRESENT_PROFILE") != nullptr;
  const auto now = [&] {
    return profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
  };
  const auto tp0 = now();
  int ww = 0, wh = 0;
  SDL_GetWindowSize(win_, &ww, &wh);
  if (ww != out_->panel_width() || wh != out_->panel_height()) {
    // A resize is followed from begin_frame() on the emulation thread, never here.
    if (!direct_lost_) {
      direct_lost_ = true;
      std::fprintf(stderr, "video: window %dx%d but the scanout panel is %dx%d; not presented\n", ww, wh,
                   out_->panel_width(), out_->panel_height());
    }
    return;
  }
  const int lw = scaled_w_, lh = scaled_h_;
  if (lw <= 0 || lh <= 0) {
    return;
  }
  // RG DS: one view, an enhanced screen exactly the canvas's size (the RG DS panel at 2x-5x, where the tier scales):
  // the canvas would be a copy of the frame's own private copy, so that copy stands in for it. The memory bus is
  // what a frame waits on at 3x and up, and this is one 1.2 MB copy fewer a frame (DS_SCANOUT_CANVAS=1: always the
  // canvas).
  static const bool always_canvas = std::getenv("DS_SCANOUT_CANVAS") && std::atoi(std::getenv("DS_SCANOUT_CANVAS"));
  u32* frame = nullptr;
  int native = -1;
  if (own && !always_canvas && nviews_ == 1 && reading_ == Reading::Off) {
    const View& v = views_[0];
    const int s = v.screen;
    const bool full = v.shown && !v.rect.x && !v.rect.y && v.rect.w == lw && v.rect.h == lh;
    if (full && sized[s] && static_cast<int>(width) == lw && static_cast<int>(height) == lh &&
        (v.direct || inset_alpha_ >= 255)) {
      frame = fb[s];
    } else if (full && !sized[s] && v.direct && !rot_ && !ScreenFilter::selected() && xrun_[s][SCREEN_W] == lw) {
      // Expand straight into the panel buffer, saving a 3 MiB write and read on the Plus.
      native = s;
      frame = fb[s];
    }
  }
  if (frame) {
    view_coloured_[0] = view_coloured_[1] = false;
    canvas_sig_ = ~0ull; // rebuild the stale canvas when it is next used
  } else {
    compose_canvas(fb, width, height, sized, lw, lh);
    frame = canvas_.data();
  }
  if (profile) {
    ++direct_frames_;
    direct_compose_ns_ += static_cast<u64>((now() - tp0).count());
  }
  present_frame(frame, lw, lh, tag, native);
}

// The views onto the canvas: an enhanced screen copied, a native one scaled by the scanline tables, an inset blended
// at its alpha.
void Display::compose_canvas(const u32* const fb[SCREENS], u32 width, u32 height, const bool* sized, int lw, int lh) {
  // The canvas starts black, and again whenever the views move.
  u64 sig = static_cast<u64>(nviews_) * 31 + static_cast<u64>(lw) * 7 + static_cast<u64>(lh);
  for (int i = 0; i < nviews_; ++i) {
    const View& v = views_[i];
    sig = sig * 1000003u + static_cast<u64>(v.rect.x) * 31 + static_cast<u64>(v.rect.y) * 131 +
          static_cast<u64>(v.rect.w) * 1031 + static_cast<u64>(v.rect.h) * 8191 + static_cast<u64>(v.screen) +
          (v.shown ? 7u : 0u);
  }
  // Reading a manual, every frame starts black: the bridge may draw outside the views (the HUD in the margins
  // beside the stacked pair, the reader over the blank panel).
  if (canvas_.size() != static_cast<size_t>(lw) * lh || sig != canvas_sig_ || reading_ != Reading::Off) {
    canvas_.assign(static_cast<size_t>(lw) * lh, 0xFF000000u);
    canvas_sig_ = sig;
  }
  view_coloured_[0] = view_coloured_[1] = false;
  for (int i = 0; i < nviews_; ++i) {
    const View& v = views_[i];
    if (!v.shown || v.rect.w <= 0 || v.rect.h <= 0) {
      continue;
    }
    const int s = v.screen;
    const u32 sw = sized[s] ? width : SCREEN_W, sh = sized[s] ? height : SCREEN_H;
    // The view clipped to the canvas (an overscaled view hangs over; an inset can sit at the edge).
    const int y_lo = std::max(0, -v.rect.y), y_hi = std::min(v.rect.h, lh - v.rect.y);
    const int x_lo = std::max(0, -v.rect.x), x_hi = std::min(v.rect.w, lw - v.rect.x);
    if (y_hi <= y_lo || x_hi <= x_lo) {
      continue;
    }
    const bool blend = !v.direct && inset_alpha_ < 255;
    auto put = [&](int y, const u32* src, size_t nx) {
      u32* dst = canvas_.data() + static_cast<size_t>(v.rect.y + y) * lw + v.rect.x + x_lo;
      if (blend) {
        blend_row(dst, src, nx, inset_alpha_);
      } else {
        std::memcpy(dst, src, nx * sizeof(u32));
      }
    };
    if (sw == SCREEN_W && sh == SCREEN_H) {
      // Native: the scanline scaler's own table for this view (build_scale):
      // a direct view's runs are relative to its first kept column, an
      // inset's to its left edge; each source line fills its run of rows.
      const u16* xr = xrun_[s].data();
      const u32 rw = xr[SCREEN_W];
      const bool coloured = ScreenFilter::selected() != 0;
      view_coloured_[i] = coloured;
      filter_line_.resize(SCREEN_W);
      const size_t skip = v.direct ? 0 : static_cast<size_t>(x_lo);
      if (rw <= skip) {
        continue;
      }
      const size_t nx = std::min<size_t>(rw - skip, static_cast<size_t>(x_hi - x_lo));
      scratch_row_.resize(static_cast<size_t>(rw) + 64);
      for (u32 line = 0; line < SCREEN_H; ++line) {
        const int y0 = static_cast<int>((line * v.rect.h + SCREEN_H - 1) / SCREEN_H),
                  y1 = static_cast<int>(((line + 1) * v.rect.h + SCREEN_H - 1) / SCREEN_H);
        const int ya = std::max(y0, y_lo), yb = std::min(y1, y_hi);
        if (ya >= yb) {
          continue;
        }
        const u32* line_px = fb[s] + static_cast<size_t>(line) * SCREEN_W;
        // A screen filter's colour on the DS's own pixels, before they are scaled up (screen_filter.h): a
        // fraction of the panel's pixels; filter_frame() lays the pattern on afterwards.
        if (coloured && ScreenFilter::colour_row(filter_line_.data(), line_px, static_cast<int>(SCREEN_W))) {
          line_px = filter_line_.data();
        }
        gpu::kern::active::scale_row(line_px, xr, scratch_row_.data());
        for (int y = ya; y < yb; ++y) {
          put(y, scratch_row_.data() + skip, nx);
        }
      }
    } else if (v.rect.w == static_cast<int>(sw) && v.rect.h == static_cast<int>(sh)) {
      // The enhanced image is the view's size: straight in.
      for (int y = y_lo; y < y_hi; ++y) {
        put(y, fb[s] + static_cast<size_t>(y) * sw + x_lo, static_cast<size_t>(x_hi - x_lo));
      }
    } else if (reading_ == Reading::Pair && sw > 1 && sh > 1) {
      // The stacked pair is smaller than the enhanced picture (half on the RG DS, 4/5 on the Plus): bilinear,
      // which at half is a 2x2 average, as nearest would drop whole lines of the art.
      const size_t nx = static_cast<size_t>(x_hi - x_lo);
      scratch_map_.resize(nx);
      scratch_weight_.resize(nx);
      // Source position of a destination pixel's centre, in 1/256ths, kept inside the last pair of pixels.
      const auto at = [](int d, u32 src, int dst) {
        const s64 u = static_cast<s64>(2 * d + 1) * src * 128 / dst - 128;
        return static_cast<u32>(std::clamp<s64>(u, 0, static_cast<s64>(src - 1) * 256 - 1));
      };
      for (size_t x = 0; x < nx; ++x) {
        const u32 u = at(x_lo + static_cast<int>(x), sw, v.rect.w);
        scratch_map_[x] = static_cast<u16>(u >> 8);
        scratch_weight_[x] = static_cast<u16>(u & 255);
      }
      const auto mix = [](u32 p, u32 q, u32 f) {
        const u32 rb = (((p & 0xFF00FFu) * (256 - f) + (q & 0xFF00FFu) * f) >> 8) & 0xFF00FFu;
        const u32 g = (((p & 0xFF00u) * (256 - f) + (q & 0xFF00u) * f) >> 8) & 0xFF00u;
        return 0xFF000000u | rb | g;
      };
      scratch_row_.resize(nx + 64);
      for (int y = y_lo; y < y_hi; ++y) {
        const u32 t = at(y, sh, v.rect.h), fy = t & 255;
        const u32* r0 = fb[s] + static_cast<size_t>(t >> 8) * sw;
        const u32* r1 = r0 + sw;
        for (size_t x = 0; x < nx; ++x) {
          const u32 i = scratch_map_[x], fx = scratch_weight_[x];
          scratch_row_[x] = mix(mix(r0[i], r0[i + 1], fx), mix(r1[i], r1[i + 1], fx), fy);
        }
        put(y, scratch_row_.data(), nx);
      }
    } else {
      // Another size (an odd layout): nearest, with the column map built once.
      const size_t nx = static_cast<size_t>(x_hi - x_lo);
      scratch_map_.resize(nx);
      for (size_t x = 0; x < nx; ++x) {
        scratch_map_[x] =
            static_cast<u16>(std::min<u32>(sw - 1, static_cast<u32>((x_lo + x) * sw / static_cast<u32>(v.rect.w))));
      }
      scratch_row_.resize(nx + 64);
      for (int y = y_lo; y < y_hi; ++y) {
        const u32* src =
            fb[s] +
            static_cast<size_t>(std::min<u32>(sh - 1, static_cast<u32>(y) * sh / static_cast<u32>(v.rect.h))) * sw;
        for (size_t x = 0; x < nx; ++x) {
          scratch_row_[x] = src[scratch_map_[x]];
        }
        put(y, scratch_row_.data(), nx);
      }
    }
  }
}

// Give the bridge a finished frame for overlays, capture and telemetry.
// A native view finishes in the panel buffer itself, so run its hook there.
void Display::present_frame(u32* frame, int lw, int lh, int tag, int native, bool filled) {
  static const bool profile = std::getenv("DS_PRESENT_PROFILE") != nullptr;
  const auto now = [&] {
    return profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
  };
  auto hook_time = std::chrono::steady_clock::duration::zero();
  const auto tp1 = now();
  const auto hook = rgds::present_hook();
  if (native < 0 && hook) {
    hook(display_shown_, frame, lw, lh, lw);
  }
  // begin_frame() blocks only while the panel is two frames behind.
  const auto tp2 = now();
  u32* px = filled ? frame : out_->begin_frame();
  if (!px) {
    if (!direct_lost_) {
      direct_lost_ = true;
      std::fprintf(stderr, "video: the scanout tier gave no buffer; frames not presented\n");
    }
    return;
  }
  const auto tp3 = now();
  const int dp = out_->stride();
  switch (rot_) {
  case 90:
    rot90(frame, lw, lh, px, dp);
    break;
  case 180:
    rot180(frame, lw, lh, px, dp);
    break;
  case 270:
    rot270(frame, lw, lh, px, dp);
    break;
  default:
    if (native >= 0) {
      scratch_row_.resize(lw);
      expand_native(frame, xrun_[native].data(), scratch_row_.data(), px, dp, lh);
      if (hook) {
        const auto start = now();
        hook(display_shown_, px, lw, lh, dp);
        hook_time = now() - start;
      }
    } else if (!filled && !filter_frame(px, dp, frame, lw, lh)) {
      for (int y = 0; y < lh; ++y) {
        std::memcpy(px + static_cast<size_t>(y) * dp, frame + static_cast<size_t>(y) * lw,
                    static_cast<size_t>(lw) * sizeof(u32));
      }
    }
  }
  // Mailbox (scanout.h): a frame that started on time, after one that did,
  // may be dropped at the panel's pending flip (the tier decides at that
  // vblank), so the next frame lands on the next vblank rather than every
  // frame a refresh behind; a frame that started late (the pacer's catch-up
  // after a long one), or follows one, is kept, so a slow stretch shows
  // every frame and the catch-up does not cost a dropped frame two later.
  // DS_KMS_DROP=0 never drops, =1 may drop late-started frames too.
  static const int drop_env = [] {
    const char* e = std::getenv("DS_KMS_DROP");
    return e ? std::atoi(e) : -1;
  }();
  const auto tp3b = now();
  out_->set_drop_if_pending(drop_env == 1 || (drop_env != 0 && (tag & 3) == 0));
  out_->set_present_tag(tag & ~2); // the flip's record (KmsFlips::Flip::tag): this frame started late, and which it is
  out_->end_frame();
  static const bool prompt = !std::getenv("DS_KMS_PROMPT") || std::atoi(std::getenv("DS_KMS_PROMPT")) != 0;
  if (prompt) {
    out_->issue_queued(); // DS_KMS_PROMPT=0: a queued frame waits for the next frame's present, as before
  }
  if (profile) {
    const auto tp4 = std::chrono::steady_clock::now();
    direct_hook_ns_ += static_cast<u64>((tp2 - tp1 + hook_time).count());
    direct_begin_ns_ += static_cast<u64>((tp3 - tp2).count());
    direct_copy_ns_ += static_cast<u64>((tp3b - tp3 - hook_time).count());
    direct_flip_ns_ += static_cast<u64>((tp4 - tp3b).count());
  }
}

// RG DS: the selected screen filter (screen_filter.h) in the copy into the panel's buffer, view by view; false, having
// written nothing, when no filter is on. Outside the views the frame is copied as it is.
bool Display::filter_frame(u32* px, int dp, const u32* frame, int lw, int lh) {
  if (!ScreenFilter::selected()) {
    return false;
  }
  int n = 0;
  frontend::Rect r[SCREENS];
  bool coloured[SCREENS] = {};
  for (int i = 0; i < nviews_; ++i) {
    const View& v = views_[i];
    // Clipped to the frame; an inset blended over the other view is left plain where it overlaps.
    const int x0 = std::max(0, v.rect.x), y0 = std::max(0, v.rect.y);
    const int x1 = std::min(lw, v.rect.x + v.rect.w), y1 = std::min(lh, v.rect.y + v.rect.h);
    if (v.shown && x1 > x0 && y1 > y0 && (v.direct || inset_alpha_ >= 255)) {
      coloured[n] = view_coloured_[i];
      r[n++] = {x0, y0, x1 - x0, y1 - y0};
    }
  }
  if (!n) {
    return false;
  }
  const bool whole = n == 1 && r[0].x == 0 && r[0].y == 0 && r[0].w == lw && r[0].h == lh;
  if (!whole) {
    for (int y = 0; y < lh; ++y) {
      std::memcpy(px + static_cast<size_t>(y) * dp, frame + static_cast<size_t>(y) * lw,
                  static_cast<size_t>(lw) * sizeof(u32));
    }
  }
  for (int i = 0; i < n; ++i) {
    // The pattern follows the whole view, not its clipped part; views hang over the panel only when overscaled.
    filter_.draw(px, dp, frame, lw, r[i].x, r[i].y, r[i].w, r[i].h, coloured[i]);
  }
  // DS_FILTER_DUMP=<path>: the 300th filtered frame of each panel as written, <path>-<display>.ppm (checks only).
  static const char* dump = std::getenv("DS_FILTER_DUMP");
  if (dump && ++filter_frames_ == 300) {
    const std::string path = std::string(dump) + "-" + std::to_string(display_shown_) + ".ppm";
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
      std::fprintf(f, "P6 %d %d 255\n", lw, lh);
      std::vector<u8> row(static_cast<size_t>(lw) * 3);
      for (int y = 0; y < lh; ++y) {
        for (int x = 0; x < lw; ++x) {
          const u32 v = px[static_cast<size_t>(y) * dp + x];
          row[size_t(x) * 3] = u8(v >> 16), row[size_t(x) * 3 + 1] = u8(v >> 8), row[size_t(x) * 3 + 2] = u8(v);
        }
        std::fwrite(row.data(), 1, row.size(), f);
      }
      std::fclose(f);
    }
  }
  return true;
}

void Display::draw_renderer(const u32* const fb[SCREENS], u32 width, u32 height, const bool* enhanced) {
  if (ren_) {
    for (int i = 0; i < SCREENS; ++i) {
      const u32 w = !enhanced || enhanced[i] ? width : SCREEN_W;
      const u32 h = !enhanced || enhanced[i] ? height : SCREEN_H;
      if (w == texture_width_[i] && h == texture_height_[i]) {
        continue;
      }
      SDL_Texture* next = SDL_CreateTexture(ren_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
      if (!next) {
        return;
      }
      SDL_DestroyTexture(tex_[i]);
      tex_[i] = next;
      texture_width_[i] = w;
      texture_height_[i] = h;
      ++prof_recreated_;
    }
  }
  if (gpu_) {
    draw_gpu(fb);
    return;
  }
  if (disp_) {
    if (disp_->overlay_available()) {
      disp_->overlay_changed(canvas_taken_);
      canvas_taken_ = false;
    }
    const u32* slots[DispOut::VIEWS] = {nullptr, nullptr};
    for (int i = 0; i < nviews_ && i < DispOut::VIEWS; ++i) {
      slots[i] = views_[i].shown ? fb[views_[i].screen] : nullptr;
    }
    disp_->set_inset_alpha(inset_alpha_);
    disp_->present(slots);
    return;
  }
  if (!ren_) {
    return; // renderer tier only; scanline tiers use begin_frame/end_frame
  }
  // DS_PRESENT_PROFILE=1: texture upload, draw, the glFinish below and SDL_RenderPresent
  // (the swap; the flip wait too, unless KmsFlips took it) per window, reported at close.
  static const bool profile = std::getenv("DS_PRESENT_PROFILE") != nullptr;
  // HD 2D: the swap waits until the GPU has drawn the picture. Its shader and the 3D of the next frames share the GPU,
  // and without the wait more frames are dropped, on one panel more than on the other (Mario Kart on the RG DS Plus,
  // skipped top/bottom: 5x 22/33% -> 14/14%, 4x 5/13% -> 3/3%). DS_PRESENT_FINISH=0/1 overrides.
  static const int finish = [] {
    const char* e = std::getenv("DS_PRESENT_FINISH");
    return e ? int(std::atoi(e) != 0) : -1;
  }();
  using GlFinish = void (*)();
  static const GlFinish gl_finish = reinterpret_cast<GlFinish>(SDL_GL_GetProcAddress("glFinish"));
  bool hd = false;
  const auto now = [&] {
    return profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
  };
  // DS_PRESENT_TEST=clear|upload|copy (measurement only, the picture is wrong): leave out the texture upload, the
  // draw, or both, to see what each costs the GPU.
  static const int test = [] {
    const char* e = std::getenv("DS_PRESENT_TEST");
    return !e ? 0 : !std::strcmp(e, "clear") ? 1 : !std::strcmp(e, "upload") ? 2 : !std::strcmp(e, "copy") ? 3 : 0;
  }();
  const auto t0 = now();
  SDL_SetRenderDrawColor(ren_, 0, 0, 0, 255);
  SDL_RenderClear(ren_);
  u64 upload_ns = 0;
  for (int i = 0; i < nviews_; ++i) {
    const View& v = views_[i];
    if (!v.shown) {
      continue;
    }
    const auto tu = now();
    if (test != 1 && test != 3) {
      SDL_UpdateTexture(tex_[v.screen], nullptr, fb[v.screen], static_cast<int>(texture_width_[v.screen]) * 4);
      hd_rules_upload(v.screen);
      hd |= hd_rules_in_flight_[v.screen] != nullptr;
    }
    if (profile) {
      upload_ns += static_cast<u64>((std::chrono::steady_clock::now() - tu).count());
    }
    if (test == 1 || test == 2) {
      continue;
    }
    // Textures are per screen, not per view, so the alpha mod is scoped to
    // the inset's copy or a screen swap would carry it to the large view.
    const bool translucent = !v.direct && inset_alpha_ < 255;
    if (translucent) {
      SDL_SetTextureBlendMode(tex_[v.screen], SDL_BLENDMODE_BLEND);
      SDL_SetTextureAlphaMod(tex_[v.screen], inset_alpha_);
    }
    SDL_RenderCopy(ren_, tex_[v.screen], nullptr, reinterpret_cast<const SDL_Rect*>(&v.rect));
    if (translucent) {
      SDL_SetTextureAlphaMod(tex_[v.screen], 255);
      SDL_SetTextureBlendMode(tex_[v.screen], SDL_BLENDMODE_NONE);
    }
  }
  // KMSDRM: this window's previous page flip is done before SDL's swap,
  // which would otherwise wait for it on the fd every window shares.
  const auto t1 = now();
  if (gl_finish && (finish < 0 ? hd : finish != 0)) {
    SDL_RenderFlush(ren_);
    gl_finish();
  }
  const auto tf = now();
  if (flips_) {
    flips_->before(flip_slot_);
  }
  const auto t2 = now();
  SDL_RenderPresent(ren_);
  if (flips_) {
    flips_->after(flip_slot_, tag_in_flight_);
  }
  if (!profile) {
    return;
  }
  const u64 swap = static_cast<u64>((std::chrono::steady_clock::now() - t2).count());
  ++prof_frames_;
  prof_draw_ns_ += static_cast<u64>((t1 - t0).count());
  prof_swap_ns_ += swap;
  prof_upload_ns_ += upload_ns;
  prof_finish_ns_ += static_cast<u64>((tf - t1).count());
  if (swap > prof_swap_max_ns_) {
    prof_swap_max_ns_ = swap;
  }
}

void Display::set_page(bool on) {
  sync();
  page_ = on;
  if (disp_) {
    disp_->set_divisor(on ? 1 : disp_divisor_);
  }
}

void Display::toggle_fullscreen() {
  sync();
  if (disp_) {
    return; // the panel is the window
  }
  fullscreen_ = !fullscreen_;
  SDL_SetWindowFullscreen(win_, fullscreen_ ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
  layout();
  build_scale();
  margins_dirty_ = true;
}

void Display::set_layout(const Layout& l) {
  sync();
  if (only_screen_ >= 0) {
    return;
  }
  if (disp_) {
    layout_ = l;
    layout();
    if (chunky_) {
      build_source_scale();
    }
    return;
  }
  const Mode was = layout_.mode;
  layout_ = l;
  if (!fullscreen_ && was != l.mode) {
    int pw = 0;
    for (int i = 0; i < nviews_; ++i) {
      if (views_[i].shown) {
        pw = std::max(pw, views_[i].rect.w);
      }
    }
    int nw = 0, nh = 0;
    natural_size(l, std::max(1.0, static_cast<double>(pw) / SCREEN_W), nw, nh);
    if (rotated()) {
      std::swap(nw, nh); // the window is the presented side
    }
    SDL_SetWindowSize(win_, nw, nh);
  }
  layout();
  build_scale();
  margins_dirty_ = true;
}

bool Display::map_point(int wx, int wy, int& screen, int& sx, int& sy) const {
  // Pointer events arrive in presented pixels; inverse of rotate_out()'s mapping.
  if (rot_ && scaled_) {
    const int lw = scaled_w_, lh = scaled_h_;
    int lx = wx, ly = wy;
    switch (rot_) {
    case 270:
      lx = lw - 1 - wy;
      ly = wx;
      break;
    case 90:
      lx = wy;
      ly = lh - 1 - wx;
      break;
    case 180:
      lx = lw - 1 - wx;
      ly = lh - 1 - wy;
      break;
    default:
      break;
    }
    wx = lx;
    wy = ly;
  }
  for (int i = nviews_ - 1; i >= 0; --i) {
    const View& v = views_[i];
    if (!v.shown) {
      continue;
    }
    if (wx < v.rect.x || wx >= v.rect.x + v.rect.w || wy < v.rect.y || wy >= v.rect.y + v.rect.h) {
      continue;
    }
    screen = v.screen;
    sx = (wx - v.rect.x) * static_cast<int>(SCREEN_W) / v.rect.w;
    sy = (wy - v.rect.y) * static_cast<int>(SCREEN_H) / v.rect.h;
    return true;
  }
  return false;
}

// ---- per-scanline scaling ---------------------------------------------------

bool Display::out_size(int& w, int& h) const {
  if (disp_) {
    w = disp_->logical_w();
    h = disp_->logical_h();
    return true;
  }
  if (ren_) {
    return SDL_GetRendererOutputSize(ren_, &w, &h) == 0;
  }
  if (!win_) {
    return false;
  }
  // Window size is the truth on a scanout tier: the shm surface can lag a
  // configure by a frame, and KMSDRM has no window surface to ask at all.
  if (out_) {
    if (out_->scales()) { // the frame's own size: the display engine puts it on the panel
      w = out_->width();
      h = out_->height();
      return true;
    }
    SDL_GetWindowSize(win_, &w, &h);
    if (rotated()) {
      std::swap(w, h);
    }
    return w > 0 && h > 0;
  }
  SDL_Surface* s = SDL_GetWindowSurface(win_);
  if (!s) {
    return false;
  }
  w = s->w;
  h = s->h;
  if (rotated()) {
    std::swap(w, h);
  }
  return true;
}

// Chunky on the display-engine tier. Panel cell P must be a whole number D
// of DS pixels under the DE's fit (P dividing the view's panel rect into a
// count that divides 256x192). Auto picks the smallest such P in 4..16.
// Two ways to draw it: in the scaler (DispOut::set_divisor) when every
// shown view and the canvas divide by D -- box-downscale each view by D
// (cells' mean), DE's nearest table enlarges them whole, no DS-resolution
// work. Otherwise at source: the scanline scaler flattens cells/pairs at
// 1:1 into src_side_, which end_frame hands to the layer instead of the
// core's framebuffer.
void Display::build_source_scale() {
  const double s = disp_ ? disp_->fit_scale() : 0.0;
  // First the cell each view would get, and whether the scaler can draw them.
  u32 D_hw = 0;
  bool hw = disp_ != nullptr && chunky_cell_ != 0 && s > 0.0;
  int cw = 0, chh = 0;
  natural_size(layout_, 1.0, cw, chh);
  for (int i = 0; hw && i < nviews_; ++i) {
    const View& v = views_[i];
    if (!v.shown) {
      continue;
    }
    const u32 pw = static_cast<u32>(std::lround(v.rect.w * s)), ph = static_cast<u32>(std::lround(v.rect.h * s));
    u32 D = 0;
    if (pw >= SCREEN_W && ph >= SCREEN_H) {
      auto fits = [&](u32 p) {
        if (p < 2 || pw % p || ph % p) {
          return false;
        }
        const u32 cx = pw / p, cy = ph / p;
        return SCREEN_W % cx == 0 && SCREEN_H % cy == 0 && SCREEN_W / cx == SCREEN_H / cy &&
               SCREEN_W / cx <= ds::gpu::Gpu::CELL_TAPS;
      };
      u32 P = 0;
      if (chunky_cell_ > 0) {
        for (u32 p = static_cast<u32>(chunky_cell_); p >= 2 && !P; --p) {
          if (fits(p)) {
            P = p;
          }
        }
      } else {
        for (u32 p = 4; p <= 16 && !P; ++p) {
          if (fits(p)) {
            P = p;
          }
        }
      }
      D = P ? SCREEN_W / (pw / P) : 0;
      if (D < 2) {
        hw = false; // no whole cell: pairs at source
      } else if (D_hw && D != D_hw) {
        hw = false; // views disagree
      } else {
        D_hw = D;
      }
    }
    if (D_hw && (v.rect.w % D_hw || v.rect.h % D_hw || v.rect.x % D_hw || v.rect.y % D_hw)) {
      hw = false;
    }
  }
  if (hw && (!D_hw || cw % D_hw || chh % D_hw)) {
    hw = false;
  }
  disp_divisor_ = hw ? static_cast<int>(D_hw) : 1;
  if (disp_) {
    disp_->set_divisor(page_ ? 1 : disp_divisor_);
  }
  if (hw) {
    scaled_ = false; // the core's framebuffers go to the layer as they are
    for (int i = 0; i < nviews_; ++i) {
      disp_->set_view_cell(i, 1);
      src_chunky_[views_[i].screen] = false;
    }
    if (verbose()) {
      std::fprintf(stderr, "video: chunky cells of %u DS pixels drawn by the scaler\n", D_hw);
    }
    return;
  }
  scaled_ = true;
  for (int i = 0; i < nviews_; ++i) {
    const View& v = views_[i];
    std::vector<u16>& xr = xrun_[v.screen];
    xr.resize(static_cast<size_t>(SCREEN_W) + 1);
    for (u32 x = 0; x <= SCREEN_W; ++x) {
      xr[x] = static_cast<u16>(x);
    }
    xrun_plain_[v.screen] = xr;
    seam_w_[v.screen].assign(SCREEN_W, 0);
    cells_[v.screen] = {};
    src_side_[v.screen].assign(static_cast<size_t>(SCREEN_W) * SCREEN_H, 0xFF000000u);
    int cell = 2;
    const u32 pw = static_cast<u32>(std::lround(v.rect.w * s)), ph = static_cast<u32>(std::lround(v.rect.h * s));
    // Shown smaller than the screen: flattening before a downscale is only blur.
    src_chunky_[v.screen] = s > 0.0 && pw >= SCREEN_W && ph >= SCREEN_H;
    if (!src_chunky_[v.screen]) {
      if (disp_) {
        disp_->set_view_cell(i, 1);
      }
      continue;
    }
    if (chunky_cell_ != 0) {
      u32 P = 0;
      auto fits = [&](u32 p) {
        if (p < 2 || pw % p || ph % p) {
          return false;
        }
        const u32 cx = pw / p, cy = ph / p;
        return SCREEN_W % cx == 0 && SCREEN_H % cy == 0 && SCREEN_W / cx == SCREEN_H / cy &&
               SCREEN_W / cx <= ds::gpu::Gpu::CELL_TAPS;
      };
      if (chunky_cell_ > 0) {
        for (u32 p = static_cast<u32>(chunky_cell_); p >= 2 && !P; --p) {
          if (fits(p)) {
            P = p;
          }
        }
      } else {
        for (u32 p = 4; p <= 16 && !P; ++p) {
          if (fits(p)) {
            P = p;
          }
        }
      }
      ds::gpu::Gpu::CellMap m;
      const u32 D = P ? SCREEN_W / (pw / P) : 0;
      if (P && D > 1 && ds::gpu::Gpu::build_cell_axis(SCREEN_W, SCREEN_W / D, D, m.x) &&
          ds::gpu::Gpu::build_cell_axis(SCREEN_H, SCREEN_H / D, D, m.y)) {
        cells_[v.screen] = std::move(m);
        cell = static_cast<int>(D);
        for (u32 x = 0; x <= SCREEN_W; ++x) {
          xr[x] = static_cast<u16>(std::min(x, SCREEN_W / D) * D);
        }
        if (verbose() || (chunky_cell_ > 0 && P != static_cast<u32>(chunky_cell_))) {
          std::fprintf(stderr, "video: chunky cells of %u px on %ux%u = %u DS pixels at source\n", P, pw, ph, D);
        }
      } else {
        std::fprintf(stderr, "video: no %s cell is whole DS pixels on %ux%u; 2x2 pairs at source\n",
                     chunky_cell_ > 0 ? "such" : "auto", pw, ph);
      }
    }
    if (cell == 2) {
      for (u32 x = 1; x < SCREEN_W; x += 2) {
        xr[x] = xr[x + 1];
      }
    }
    if (disp_) {
      disp_->set_view_cell(i, cell);
    }
  }
}

void Display::build_scale() {
  if (!scaled_ || !win_ || disp_) {
    return; // the display-engine tier's tables are fixed at open()
  }
  if (out_) {
    // No window surface to fetch on KMSDRM, and asking would build a renderer.
    surf_ = nullptr;
    phys_w_ = out_->width();
    phys_h_ = out_->height();
  } else {
    surf_ = SDL_GetWindowSurface(win_); // recreated by SDL on resize
    if (!surf_) {
      scaled_ = false;
      return;
    }
    if (surf_->format->BytesPerPixel != 4) {
      std::fprintf(stderr, "window surface is %d bpp, not 32; using the framebuffer path\n",
                   surf_->format->BytesPerPixel);
      scaled_ = false;
      return;
    }
    phys_w_ = surf_->w;
    phys_h_ = surf_->h;
  }
  // Views/tables are in the logical frame; under rotation that's the staging
  // buffer, the presented buffer's size turned back.
  scaled_w_ = phys_w_;
  scaled_h_ = phys_h_;
  if (rotated()) {
    std::swap(scaled_w_, scaled_h_);
  }
  if (rot_) {
    stage_.assign(static_cast<size_t>(scaled_w_) * scaled_h_, 0);
  } else {
    stage_.clear();
    stage_.shrink_to_fit();
  }

  // Inverse of the dst_x -> src_x = dst_x * SCREEN_W / rect.w map used by
  // draw()/map_point(): source pixel s covers [xrun[s], xrun[s+1]). One
  // table per view. The largest shown view sets the chunky cell the others follow.
  int ref_view = 0;
  for (int i = 1; i < nviews_; ++i) {
    if (views_[i].shown && (!views_[ref_view].shown || views_[i].rect.w > views_[ref_view].rect.w)) {
      ref_view = i;
    }
  }
  const int order[SCREENS] = {ref_view, 1 - ref_view}; // the reference first, so ref_D is set
  double ref_D = 2.0;
  for (int oi = 0; oi < nviews_; ++oi) {
    const int i = order[oi];
    const View& v = views_[i];
    std::vector<u16>& xr = xrun_[v.screen];
    xr.resize(static_cast<size_t>(SCREEN_W) + 1);
    // A direct view scaled past the buffer (integer overscale) is cropped:
    // runs outside [x0, x1) collapse to empty (scale_row skips them), rest
    // relative to x0. Rows are cropped the same way by targets(). An inset
    // is never cropped here; blit_insets clips it at the edge.
    const u32 x0 = v.direct ? static_cast<u32>(std::max(0, -v.rect.x)) : 0u;
    const u32 x1 =
        v.direct ? static_cast<u32>(std::clamp(scaled_w_ - v.rect.x, 0, v.rect.w)) : static_cast<u32>(v.rect.w);
    const bool cropped =
        v.direct && (x0 > 0 || x1 < static_cast<u32>(v.rect.w) || v.rect.y < 0 || v.rect.y + v.rect.h > scaled_h_);
    for (u32 x = 0; x <= SCREEN_W; ++x) {
      const u32 raw = (x * static_cast<u32>(v.rect.w) + SCREEN_W - 1) / SCREEN_W;
      xr[x] = static_cast<u16>(std::clamp(raw, x0, x1) - x0);
    }
    xrun_plain_[v.screen] = xr;
    // Chunky: the even pixel's run widens over the odd one's (left as a
    // zero-length run scale_row skips); destination coverage is unchanged.
    cells_[v.screen] = {};
    src_chunky_[v.screen] = chunky_;
    bool pair = chunky_;
    if (chunky_) {
      // Cell of P panel pixels needs P to divide both dimensions, <=256 cells across.
      const u32 w = static_cast<u32>(v.rect.w), h = static_cast<u32>(v.rect.h);
      u32 P = 0;
      // A cropped view takes the pairs instead (exact cells at a whole scale anyway).
      auto fits = [&](u32 p) {
        return !cropped && p >= 2 && w % p == 0 && h % p == 0 && w / p <= SCREEN_W;
      };
      // Largest view chooses the cell (steps down to the nearest divisor,
      // never below auto's floor of 4). Other views match its DS-pixel cell
      // size rather than its panel-pixel one, so the smaller screen isn't
      // the coarsest; a view shown smaller than the screen goes plain.
      if (i == ref_view) {
        if (chunky_cell_ > 0) {
          for (u32 p = static_cast<u32>(chunky_cell_); p >= 4 && !P; --p) {
            if (fits(p)) {
              P = p;
            }
          }
        } else if (chunky_cell_ < 0) {
          for (u32 p = 4; p <= 16 && !P; ++p) {
            if (fits(p)) {
              P = p;
            }
          }
        }
        ref_D = P ? static_cast<double>(SCREEN_W) * P / w : 2.0;
      } else if (w < SCREEN_W || h < SCREEN_H) {
        src_chunky_[v.screen] = false;
        pair = false;
        if (verbose()) {
          std::fprintf(stderr, "video: view %ux%u is below the screen; no chunky\n", w, h);
        }
      } else if (chunky_cell_ != 0) {
        double best = 1e9;
        for (u32 p = 2; p <= 64; ++p) {
          if (fits(p)) {
            const double d = std::fabs(static_cast<double>(SCREEN_W) * p / w - ref_D);
            if (d < best - 1e-9) {
              best = d;
              P = p;
            }
          }
        }
      }
      ds::gpu::Gpu::CellMap m;
      if (P && ds::gpu::Gpu::build_cell_axis(SCREEN_W, w / P, P, m.x) &&
          ds::gpu::Gpu::build_cell_axis(SCREEN_H, h / P, P, m.y)) {
        cells_[v.screen] = std::move(m);
        pair = false;
        // The cells' xrun: cell i covers [i*P, (i+1)*P); entries past the
        // last cell are empty runs.
        for (u32 x = 0; x <= SCREEN_W; ++x) {
          xr[x] = static_cast<u16>(std::min(x, w / P) * P);
        }
        // The chosen cell is chatter unless it is not the one asked for;
        // that is said once, with what was used instead.
        static bool told = false;
        if (i == ref_view && chunky_cell_ > 0 && P != static_cast<u32>(chunky_cell_) && !told) {
          told = true;
          std::fprintf(stderr, "video: no %d px cell divides %ux%u; using %u\n", chunky_cell_, w, h, P);
        } else if (verbose()) {
          std::fprintf(stderr, "video: chunky cells %ux%u of %u px (%.2f DS pixels)\n", w / P, h / P, P,
                       static_cast<double>(SCREEN_W) * P / w);
        }
      } else if (!src_chunky_[v.screen]) {
      } else if (chunky_cell_ && cropped) {
        if (verbose()) {
          std::fprintf(stderr, "video: view cropped by the overscale; 2x2 pairs\n");
        }
      } else if (chunky_cell_) {
        std::fprintf(stderr, "video: no %s cell divides %ux%u; 2x2 pairs\n", chunky_cell_ > 0 ? "such" : "auto", w, h);
      }
    }
    if (pair) {
      for (u32 x = 1; x < SCREEN_W; x += 2) {
        xr[x] = xr[x + 1];
      }
    }
    // Box-filter weights: the boundary between source pixels s and s+1 lies
    // at b = (s+1) * w / 256; when that is fractional the panel pixel it
    // falls in (the last of run s, index floor(b)) covers pixel s from its
    // left edge up to the boundary -- frac(b) of it -- and pixel s+1 for the
    // rest, 1 - frac(b). The weight stored is s+1's. Chunky pairs share a
    // boundary at s+2's, so the odd boundaries are not seams.
    std::vector<u8>& sw = seam_w_[v.screen];
    sw.assign(SCREEN_W, 0);
    for (u32 s = 0; s + 1 < SCREEN_W; ++s) {
      if (pair && !(s & 1)) {
        continue;
      }
      const u32 b = (s + 1) * static_cast<u32>(v.rect.w);
      const u32 frac = b % SCREEN_W;
      if (frac && xr[s + 1] > xr[s]) {
        sw[s] = static_cast<u8>(256 - (frac * 256) / SCREEN_W);
      }
    }
    // Bilinear: dst column x samples source u = (x+0.5)*256/w - 0.5, between
    // floor(u) and floor(u)+1. Right edge leans on pixel 254 at weight 255
    // so the kernel's pair load never reads past the row.
    std::vector<u16>& lsx = lin_sx_[v.screen];
    std::vector<u8>& lwx = lin_wx_[v.screen];
    lsx.assign(static_cast<size_t>(x1 - x0), 0);
    lwx.assign(static_cast<size_t>(x1 - x0), 0);
    for (u32 x = x0; x < x1; ++x) {
      const s32 u = static_cast<s32>(((2 * x + 1) * SCREEN_W * 128) / static_cast<u32>(v.rect.w)) - 128; // u * 256
      if (u <= 0) {
        continue;
      }
      u32 s = static_cast<u32>(u) >> 8, f = static_cast<u32>(u) & 255;
      if (s >= SCREEN_W - 1) {
        s = SCREEN_W - 2;
        f = 255;
      }
      lsx[x - x0] = static_cast<u16>(s);
      lwx[x - x0] = static_cast<u8>(f);
    }
    if (!v.direct) {
      side_[v.screen].assign(static_cast<size_t>(v.rect.w) * v.rect.h, 0);
    }
  }
}

// Screen rects are overwritten in full every frame; the rest of the surface
// (dominant modes leave gaps) is cleared row by row outside the rects only
// when the layout changed under it. `w`/`h` are the buffer's own size: on
// the dmabuf tier the shm surface can lag a configure behind it.
void Display::clear_margins(u32* px, u32 pitch, int w, int h) const {
  for (int y = 0; y < h; ++y) {
    u32* row = px + static_cast<size_t>(y) * pitch;
    int x = 0;
    int xs[SCREENS], xe[SCREENS], n = 0; // direct views in x order on this row (at most two)
    for (int i = 0; i < nviews_; ++i) {
      const View& v = views_[i];
      if (!v.direct || y < v.rect.y || y >= v.rect.y + v.rect.h) {
        continue;
      }
      xs[n] = std::min(v.rect.x, w);
      xe[n] = std::min(v.rect.x + v.rect.w, w);
      ++n;
    }
    if (n == 2 && xs[1] < xs[0]) {
      std::swap(xs[0], xs[1]);
      std::swap(xe[0], xe[1]);
    }
    for (int i = 0; i < n; ++i) {
      if (xs[i] > x) {
        std::memset(row + x, 0, static_cast<size_t>(xs[i] - x) * sizeof(u32));
      }
      x = std::max(x, xe[i]);
    }
    if (x < w) {
      std::memset(row + x, 0, static_cast<size_t>(w - x) * sizeof(u32));
    }
  }
}

// Accumulated into one rect for the frame (a modal page and a corner label
// are the two cases; a union costs a few cleared pixels, saves a list).
void Display::note_canvas_draw(int x, int y, int w, int h) {
  if (w <= 0 || h <= 0) {
    return;
  }
  if (canvas_drawn_.w == 0 || canvas_drawn_.h == 0) {
    canvas_drawn_ = SDL_Rect{x, y, w, h};
    return;
  }
  const int x0 = std::min(canvas_drawn_.x, x), y0 = std::min(canvas_drawn_.y, y);
  const int x1 = std::max(canvas_drawn_.x + canvas_drawn_.w, x + w);
  const int y1 = std::max(canvas_drawn_.y + canvas_drawn_.h, y + h);
  canvas_drawn_ = SDL_Rect{x0, y0, x1 - x0, y1 - y0};
}

void Display::clear_rect(u32* px, u32 pitch, int w, int h, const SDL_Rect& r) const {
  const int x0 = std::max(0, r.x), y0 = std::max(0, r.y);
  const int x1 = std::min(w, r.x + r.w), y1 = std::min(h, r.y + r.h);
  if (x1 <= x0 || y1 <= y0) {
    return;
  }
  for (int y = y0; y < y1; ++y) {
    std::memset(px + static_cast<size_t>(y) * pitch + x0, 0, static_cast<size_t>(x1 - x0) * sizeof(u32));
  }
}

void Display::targets(u32* px, u32 stride, int w, int h, Target out[SCREENS]) {
  frame_px_ = px;
  frame_pitch_ = stride;
  frame_w_ = w;
  frame_h_ = h;
  insets_done_ = false;
  for (int i = 0; i < nviews_; ++i) {
    const View& v = views_[i];
    if (v.direct) {
      // px at the rect's first kept row/column; runs are relative to it (see build_scale).
      const int x0 = std::max(0, -v.rect.x), y0 = std::max(0, -v.rect.y);
      const int y1 = std::clamp(h - v.rect.y, 0, v.rect.h);
      out[v.screen] = Target{px + static_cast<size_t>(v.rect.y + y0) * stride + v.rect.x + x0,
                             stride,
                             static_cast<u32>(v.rect.h),
                             xrun_[v.screen].data(),
                             seam_w_[v.screen].data(),
                             lin_sx_[v.screen].data(),
                             lin_wx_[v.screen].data(),
                             grid_on(v.screen),
                             xrun_plain_[v.screen].data(),
                             static_cast<u32>(y0),
                             static_cast<u32>(std::max(y0, y1))};
    } else {
      out[v.screen] = Target{side_[v.screen].data(),   static_cast<u32>(v.rect.w), static_cast<u32>(v.rect.h),
                             xrun_[v.screen].data(),   seam_w_[v.screen].data(),   lin_sx_[v.screen].data(),
                             lin_wx_[v.screen].data(), grid_on(v.screen),          xrun_plain_[v.screen].data()};
    }
  }
}

void Display::blend_row(u32* dst, const u32* src, size_t n, u32 alpha) {
  // Per-channel lerp, channel pairs masked apart. 0..255 alpha scaled to 0..256 so 255 is exact.
  const u32 a = alpha + (alpha >> 7), b = 256 - a;
  for (size_t i = 0; i < n; ++i) {
    const u32 d = dst[i], s = src[i];
    // Each channel product is under 2^16, so a packed pair never carries into the other.
    const u32 rb = (((s & 0x00FF00FFu) * a + (d & 0x00FF00FFu) * b) >> 8) & 0x00FF00FFu;
    const u32 g = (((s & 0x0000FF00u) * a + (d & 0x0000FF00u) * b) >> 8) & 0x0000FF00u;
    dst[i] = 0xFF000000u | rb | g;
  }
}

// Copies (or blends, if translucent) the shown side-buffer views into the
// frame. The blend reads the frame back, uncached on the scanout tiers, but
// the inset is small and sequential so it stays cheap.
void Display::blit_insets() {
  if (!frame_px_ || insets_done_) {
    return;
  }
  insets_done_ = true;
  for (int i = 0; i < nviews_; ++i) {
    const View& v = views_[i];
    if (v.direct || !v.shown) {
      continue;
    }
    // Clipped to the buffer: the large screen overscaled can push the inset's corner past the panel.
    const int x0 = std::max(0, -v.rect.x), x1 = std::min(v.rect.w, frame_w_ - v.rect.x);
    if (x1 <= x0) {
      continue;
    }
    for (int y = std::max(0, -v.rect.y); y < std::min(v.rect.h, frame_h_ - v.rect.y); ++y) {
      u32* dst = frame_px_ + static_cast<size_t>(v.rect.y + y) * frame_pitch_ + v.rect.x + x0;
      const u32* src = side_[v.screen].data() + static_cast<size_t>(y) * v.rect.w + x0;
      if (inset_alpha_ == 255) {
        std::memcpy(dst, src, static_cast<size_t>(x1 - x0) * sizeof(u32));
      } else {
        blend_row(dst, src, static_cast<size_t>(x1 - x0), inset_alpha_);
      }
    }
  }
}

bool Display::begin_frame(Target out[SCREENS]) {
  if (!scaled_) {
    return false; // GPU present or the renderer: nothing here touches the present thread's side
  }
  sync();
  if (disp_) {
    for (int i = 0; i < SCREENS; ++i) {
      out[i] =
          Target{src_side_[i].data(),  SCREEN_W, SCREEN_H, xrun_[i].data(), seam_w_[i].data(), nullptr, nullptr, false,
                 xrun_plain_[i].data()};
    }
    return true;
  }
  if (out_) {
    // A configure resizes the window under us; buffers must follow before
    // anything writes at the new geometry.
    int w = 0, h = 0;
    SDL_GetWindowSize(win_, &w, &h);
    if (w != out_->width() || h != out_->height()) {
      if (!out_->reopen(win_, w, h)) {
        std::fprintf(stderr, "video: scanout resize failed; window surface from here\n");
        out_.reset();
        margins_dirty_ = true;
        layout();
        build_scale();
        // fall through to the shm path below
      } else {
        layout();
        build_scale();
        out_clean_ = 0;
      }
    }
  }
  if (out_) {
    if (u32* px = out_->begin_frame()) {
      take_frame(px, static_cast<u32>(out_->stride()), out_->width(), out_->height(), out_->current(), out);
      out_frame_ = true;
      return true;
    }
    std::fprintf(stderr, "video: scanout path lost; window surface from here\n");
    out_->close();
    out_.reset();
    margins_dirty_ = true;
    build_scale();
    if (!scaled_) {
      return false;
    }
  }
  // Fetched every frame, not cached: SDL hands back a new surface after a resize.
  SDL_Surface* s = SDL_GetWindowSurface(win_);
  if (!s) {
    return false;
  }
  if (s != surf_ || s->w != phys_w_ || s->h != phys_h_) {
    layout();
    build_scale();
    if (!scaled_) {
      return false;
    }
    margins_dirty_ = true;
  }
  if (SDL_MUSTLOCK(s) && SDL_LockSurface(s) != 0) {
    std::fprintf(stderr, "SDL_LockSurface: %s\n", SDL_GetError());
    return false;
  }
  take_frame(static_cast<u32*>(s->pixels), static_cast<u32>(s->pitch) / sizeof(u32), s->w, s->h, 0, out);
  return true;
}

void Display::take_frame(u32* px, u32 stride, int w, int h, int idx, Target out[SCREENS]) {
  if (rot_) {
    // Rotation rewrites the presented buffer in full every frame, so
    // per-buffer bookkeeping collapses to buffer 0 of the staging frame.
    phys_px_ = px;
    phys_pitch_ = stride;
    px = stage_.data();
    stride = static_cast<u32>(scaled_w_);
    w = scaled_w_;
    h = scaled_h_;
    idx = 0;
  }
  // Every buffer's margins are cleared once (tracked per index, not a
  // frame count): a buffer can come back several frames running while
  // another still holds the old layout until it's cycled back to.
  if (margins_dirty_) {
    out_clean_ = 0;
    margins_dirty_ = false;
  }
  const u32 bit = idx >= 0 && idx < 32 ? 1u << idx : 0u;
  if (!(out_clean_ & bit)) {
    clear_margins(px, stride, w, h);
    out_clean_ |= bit;
  }
  if (idx >= 0 && idx < kMaxBufs) {
    clear_rect(px, stride, w, h, canvas_prev_[idx]);
    canvas_prev_[idx] = SDL_Rect{0, 0, 0, 0};
  }
  canvas_drawn_ = SDL_Rect{0, 0, 0, 0};
  targets(px, stride, w, h, out);
}

// Insets go down before anything the frontend draws, so an overlay can't be
// buried by the PiP inset.
void Display::finish_views() {
  sync();
  if (disp_) {
    return;
  }
  blit_insets();
}

bool Display::canvas_capable() const {
  // Display-engine tier has no panel-resolution frame buffer, but its
  // overlay layer serves the same purpose regardless of the scaling path.
  if (disp_) {
    return disp_->overlay_available();
  }
  if (gpu_) {
    return true; // GPU present stage blends its own overlay plane
  }
  return scaled_; // else the canvas is the frame itself; SDL_Renderer has none
}

bool Display::canvas(CanvasView& out) const {
  sync();
  if (gpu_) {
    int lw = 0, lh = 0;
    if (!out_size(lw, lh)) {
      return false;
    }
    u32* px = gpu_->overlay(lw, lh);
    if (!px) {
      return false;
    }
    const_cast<Display*>(this)->frame_w_ = lw;
    const_cast<Display*>(this)->frame_h_ = lh;
    out = CanvasView{px, static_cast<u32>(lw), lw, lh};
    return true;
  }
  if (disp_) {
    u32* px = nullptr;
    int pitch = 0, w = 0, h = 0;
    if (!disp_->overlay(px, pitch, w, h)) {
      return false;
    }
    canvas_taken_ = true;
    out = CanvasView{px, static_cast<u32>(pitch), w, h};
    return true;
  }
  if (!frame_px_) {
    return false;
  }
  out = CanvasView{frame_px_, frame_pitch_, frame_w_, frame_h_};
  return true;
}

void Display::present() {
  sync();
  if (disp_) {
    const u32* fb[SCREENS];
    for (int i = 0; i < SCREENS; ++i) {
      fb[i] = src_side_[i].data();
    }
    draw(fb);
    return;
  }
  // Remember what was drawn to this buffer, so its next use clears it back out.
  const int idx = rot_ ? 0 : out_frame_ && out_ ? out_->current() : 0;
  if (idx >= 0 && idx < kMaxBufs) {
    canvas_prev_[idx] = canvas_drawn_;
  }
  canvas_drawn_ = SDL_Rect{0, 0, 0, 0};
  frame_px_ = nullptr;
  if (rot_ && phys_px_) {
    rotate_out(phys_px_, phys_pitch_);
    phys_px_ = nullptr;
  }
  if (out_frame_) {
    out_frame_ = false;
    out_->end_frame();
    return;
  }
  if (SDL_MUSTLOCK(surf_)) {
    SDL_UnlockSurface(surf_);
  }
  SDL_UpdateWindowSurface(win_);
}

void Display::end_frame() {
  sync();
  finish_views();
  present();
}

} // namespace ds::sdl
