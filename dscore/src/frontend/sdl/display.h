// SPDX-License-Identifier: GPL-3.0-or-later
// DSperate - Nintendo DS emulator. Copyright (C) 2026 DSperate contributors.
#pragma once
#include "frontend/sdl/gpu_present.h"
#include "frontend/sdl/video/presenter.h"
#include "core/gpu/gpu.h"
#include "frontend/video/layout.h"
#include "frontend/video/select.h"
#include "core/types.h"
#include "display_disp.h"
#include "display_drm.h" // complete types for the unique_ptr
#include "display_fbdev.h"
#include "display_wl.h"
#include "screen_filter.h"

#include <SDL2/SDL.h>

#include <memory>
#include <string>
#include <vector>

namespace ds::sdl {

class KmsFlips;

// One window showing some of the DS screens, drawn as a list of views
// (which screen goes in which rectangle). Textures belong to a renderer and
// can't be shared between windows, so they live here rather than in the app.
class Display {
public:
  static constexpr int SCREENS = 2;

  // Screen layout (frontend/video/layout.h), under the names callers use.
  using Mode = frontend::Mode;
  using Corner = frontend::Corner;
  using Layout = frontend::Layout;
  using IntScale = frontend::IntScale;

  static const char* int_scale_name(IntScale m) { return frontend::int_scale_name(m); }

  static bool parse_int_scale(const std::string& s, IntScale& m) { return frontend::parse_int_scale(s, m); }

  static double snap_scale(double s, IntScale m) { return frontend::snap_scale(s, m); }

  void set_integer_scale(IntScale m) { int_scale_ = m; }

  IntScale integer_scale() const { return int_scale_; }

  static const char* mode_name(Mode m) { return frontend::mode_name(m); }

  static bool parse_mode(const std::string& s, Mode& m) { return frontend::parse_mode(s, m); }

  static const char* corner_name(Corner c) { return frontend::corner_name(c); }

  static bool parse_corner(const std::string& s, Corner& c) { return frontend::parse_corner(s, c); }

  static void natural_size(const Layout& l, double scale, int& w, int& h) { frontend::natural_size(l, scale, w, h); }

  ~Display() { sync(); }

  bool open(const char* title, int scale, bool fullscreen, bool linear, bool vsync, const Layout& layout,
            int only_screen = -1, int display_index = 0);
  void close();

  // KMSDRM: this window's page flips, read by kms_flips.h (null elsewhere),
  // and its slot there. The frame pacer locks to them (phase_lock.h).
  KmsFlips* flips() const { return flips_; }

  int flip_slot() const { return flip_slot_; }

  ScanoutOut* scanout() const { return out_.get(); } // the scanout tier, when one is open (its flips, for the pacer)

  // A mark for the next frame's swap, carried to its flip record
  // (KmsFlips::Flip::tag): the pacer marks a frame that started late.
  void set_present_tag(int tag) { present_tag_ = tag; }

  // HD (rgds_2d=4): the core's HD rules for each screen of the next frame handed to draw*() (256x192 words, or
  // null) and its native picture. They go with the frame (the async present packs them, Hd2DRules::pack) and reach
  // the RG DS bridge as a texture paired with the screen's, so its GPU reconstruction skips its own rules pass.
  static void set_hd_rules(const u32* const rules[SCREENS], const u32* const native[SCREENS]) {
    for (int s = 0; s < SCREENS; ++s) {
      hd_rules_next_[s] = rules && native ? rules[s] : nullptr;
      hd_native_next_[s] = native ? native[s] : nullptr;
    }
  }

  void draw(const u32* const fb[SCREENS], u32 width = SCREEN_W, u32 height = SCREEN_H, const bool* enhanced = nullptr);

  bool enhanced_present() const { return ren_ != nullptr; }

  // The frame loop's present: each GPU-presenting window of `ds` takes the
  // frame on the present thread (present_thread.h) and this returns once the
  // frame is copied out, so `fb` may change straight after. The others draw
  // here, as draw() does. Every other call on a window waits for its present
  // first, so none of them sees one half done.
  static void draw_async(Display* const ds[], int n, const u32* const fb[SCREENS]);
  // RG DS: the same hand-off for SDL_Renderer windows. Each screen's image
  // (enhanced width x height, or native) is staged, and the texture upload,
  // draw and swap of every window run on the present thread, which then owns
  // their GL contexts until close(). On KMSDRM the second window gets its own
  // present thread once both windows' page flips are tracked (kms_flips.h),
  // and a frame is skipped on a present thread that is still busy rather
  // than waited for. False: draw() here instead.
  static bool draw_renderer_async(Display* const ds[], int n, const u32* const fb[SCREENS], u32 width = SCREEN_W,
                                  u32 height = SCREEN_H, const bool* enhanced = nullptr);

  // RG DS direct present: on a scanout tier (kms, dmabuf, fbdev) a finished
  // frame -- the 640x480 compose of an enhanced screen as it is, a native
  // screen scaled here with the scanline scaler's tables -- is composed on a
  // cached canvas per window, handed to the RG DS bridge's hook
  // (rgds_frontend_ui.hpp: overlay, capture, telemetry), then copied into the
  // tier's buffer and page-flipped, all on the present thread. No GPU job
  // stands between the frame and its flip. Same hand-off as
  // draw_renderer_async; a GPU presenter still open on the tier is dropped.
  // False: not a scanout tier (or its tables are missing); draw() instead.
  bool scanout_direct() const { return out_ != nullptr && !disp_ && !ren_; }

  static bool draw_scanout_async(Display* const ds[], int n, const u32* const fb[SCREENS], u32 width = SCREEN_W,
                                 u32 height = SCREEN_H, const bool* enhanced = nullptr);

  // RG DS: who copies a frame's screens for draw_scanout_async's present thread. start() copies words[s] words from
  // src[s] into dst[s] (a null src skips the screen), possibly on another thread, and returns a ticket; the present
  // thread calls wait(ticket) before it reads dst. Unset: the copy is a memcpy on the calling thread.
  struct FrameCopier {
    virtual ~FrameCopier() = default;
    virtual u64 start(u32* const dst[SCREENS], const u32* const src[SCREENS], const u32 words[SCREENS]) = 0;
    virtual void wait(u64 ticket) = 0;
  };

  static void set_frame_copier(FrameCopier* c) { copier_ = c; }

  // Frames this window did not show, its present thread still busy with the one before.
  u64 dropped() const { return dropped_; }

  // How long the draw_*_async calls since the last take waited for a present thread still busy with an earlier
  // frame, ns.
  static u64 take_lane_wait_ns() {
    const u64 w = lane_wait_ns_;
    lane_wait_ns_ = 0;
    return w;
  }

  // Per-scanline scaling: the core scales each line into place as it's
  // produced, straight into the window surface or a scanout tier's buffer
  // (dropping SDL_Renderer, since the destination must be what's actually
  // presented). draw() is unavailable while this is on. Destination tiers
  // tried in order at open(): (1) a scanout tier (scanout.h) -- DmabufOut
  // under Wayland, DrmOut under KMSDRM; DS_DMABUF=0/1 disables/requires it;
  // (2) the window surface (SDL shm under a compositor; on KMSDRM this is
  // secretly a hidden GLES renderer, see display_drm.h).
  // `grid`: full grid needs >=2x (or a >=4px chunky cell) to fit a lit pixel
  // beside a seam, so small views (PiP inset, dominant secondary) go plain;
  // a dimmed grid applies from 1x instead. See grid_on().
  // `xrun_plain`: the nearest map before chunky rewrote it into pairs/cells.
  // `y_lo`/`y_hi`: rect rows inside the buffer; only cropped under integer overscale.
  struct Target {
    u32* px;
    u32 pitch;
    u32 h;
    const u16* xrun;
    const u8* seam_w;
    const u16* lin_sx;
    const u8* lin_wx;
    bool grid;
    const u16* xrun_plain;
    u32 y_lo = 0, y_hi = 0;
  };

  bool scaling() const { return scaled_; }

  // Leave GPU present for scanline scaling (dual-window: when the other window
  // could not keep it, both must scale). False if this window was not presenting.
  bool drop_gpu_present(const char* why);
  // Fullscreen scanout: commit one blank frame and follow a resize. True once
  // the compositor's configure has arrived (or there is nothing to wait for).
  // Called before the ROM loads, so the buffers reach their final size while
  // the CMA pool is not yet full of the ROM's page cache.
  bool settle_step(const u32* const blank[SCREENS]);

  // Panel rotation on the scanline tiers (0/90/180/270, same DS_ROTATE the
  // display-engine tier reads). Drawing works in the logical (unrotated)
  // frame into a staging buffer; present() rotates that into the presented
  // buffer as one pass. Set before open() (open() also reads DS_ROTATE). No
  // effect on the SDL_Renderer fallback.
  void set_rotation(int rot) { rot_wanted_ = rot; }

  int rotation() const { return rot_; }

  // Chunky: each 2x2 block of DS pixels drawn as one cell from its top-left
  // pixel. Set before open(). cell: 0 = 2x2 pair path; N = panel pixels per
  // cell when N divides both screen dims (else pair path); -1 = auto (smallest N>=4 that does).
  void set_chunky(bool on, int cell = 0) {
    chunky_ = on;
    chunky_cell_ = cell;
  }

  bool chunky() const { return chunky_; }

  // Where frames go (frontend/video/select.h): `panel` is the boot plan's
  // panel-owning sink (Disp, Fbdev) or Count; `want` an explicit window sink
  // or Count for auto. open() tries them, then the window plan in order.
  // Set before open().
  using Sink = frontend::Sink;

  void set_sinks(Sink panel, Sink want) {
    panel_ = panel;
    want_ = want;
  }

  Sink sink() const { return sink_; } // the one open() settled on

  // LCD grid on the display-engine tier, as its overlay layer (DispOut::set_grid). Set before open().
  void set_disp_grid(u8 alpha) { disp_grid_ = alpha; }

  bool disp() const { return disp_ != nullptr; }

  // Display-engine tier: suspend the scaler's chunky divisor while a text
  // page (pause menu, loader notice) is on the panel, since it would merge
  // glyphs the way it merges DS pixels. No-op on the other tiers.
  void set_page(bool on);

  // On the display-engine tier, chunky is applied by the scanline scaler at
  // 1:1 then rotated; grid/seams/bilinear need panel pixels and are off there.
  bool effects_at_source() const { return disp_ != nullptr && scaled_; }

  // Chunky is left plain on a view shown smaller than the screen (PiP inset, dominant secondary).
  bool chunky_on(int screen) const { return src_chunky_[screen]; }

  void set_grid_strength(double s) {
    grid_strength_ = s;
  } // 0..1; dimmed grid is an overlay, needs no seam-adjacent room

  // Whether the LCD grid applies to `screen`'s view: panel cells, or >=2x
  // for the full grid and >=1x for a dimmed one (see Target::grid).
  bool grid_on(int screen) const {
    if (cells_[screen].x.cells) {
      return true;
    }
    const int need = grid_strength_ >= 1.0 ? 2 : 1;
    for (int i = 0; i < nviews_; ++i) {
      if (views_[i].screen == screen) {
        return views_[i].rect.w >= need * static_cast<int>(SCREEN_W);
      }
    }
    return true;
  }
  // GPU present stage (gpu_present.h): on a dma-buf scanout tier, a compute
  // dispatch lays 256x192 frames into the tier's buffer via Vulkan, replacing
  // the scanline scaler where the import works. Set before open().
  // video.gpu_present: Auto tries the RGA (the Rockchip 2D accelerator, which
  // leaves the GPU to the 3D layer) and then Vulkan; Rga and Vulkan are that one only.
  enum class GpuPresentMode : u8 {
    Auto,
    Rga,
    Vulkan
  };

  void set_gpu_present(bool on, GpuPresentMode mode = GpuPresentMode::Auto) {
    gpu_wanted_ = on;
    gpu_mode_ = mode;
  }

  bool gpu_present() const { return gpu_ != nullptr; }

  bool rga_present() const {
    return gpu_ && gpu_->kind() == FramePresenter::Kind::Rga;
  } // bilinear only; no grid, seams or chunky

  const void* cell_map(int screen) const { return cells_[screen].x.cells ? &cells_[screen] : nullptr; }

  // Locks the panel-sized texture and fills in one target per screen. False
  // if the lock failed, in which case the caller must fall back to draw().
  bool begin_frame(Target out[SCREENS]);
  void end_frame(); // unlock and present

  void on_resize() {
    sync();
    layout();
    build_scale();
    margins_dirty_ = true;
  }

  // Dual-window: which DS screen this window shows. The window stays on its
  // panel (and keeps that panel's hinge-side alignment); only the screen moves.
  void set_only_screen(int screen) {
    if (only_screen_ < 0 || screen == only_screen_) {
      return;
    }
    only_screen_ = screen;
    on_resize();
  }

  int only_screen() const { return only_screen_; }
  // RG DS manual reading (dual-window): this window shows both DS screens stacked (Pair), or nothing, left black
  // for the reader RG DS draws over it (Blank). Off puts the window's own screen back.
  enum class Reading : u8 {
    Off,
    Pair,
    Blank
  };

  void set_reading(Reading r) {
    if (only_screen_ < 0 || r == reading_) {
      return;
    }
    sync(); // the present thread reads these
    reading_ = r;
    nviews_ = r == Reading::Pair ? SCREENS : 1;
    on_resize();
  }

  void toggle_fullscreen();

  bool fullscreen() const { return fullscreen_; }

  // Resizes a windowed window to the new mode's natural size at the current
  // scale. Ignored on a single-screen (dual-window) display.
  void set_layout(const Layout& l);

  const Layout& current_layout() const { return layout_; }

  double dominant_ratio() const; // secondary/primary size as placed; 1 outside the dominant layouts

  // Inset opacity for the coming frame, 0..255 (frontend ramps it between
  // Layout::pip_alpha and opaque while the bottom screen is touched).
  void set_inset_alpha(u8 a) { inset_alpha_ = a; }

  u8 inset_alpha() const { return inset_alpha_; }

  // dst[i] = dst[i] + (src[i] - dst[i]) * alpha / 255 per channel, alpha
  // forced opaque. Shared with the screenshot writer.
  static void blend_row(u32* dst, const u32* src, size_t n, u32 alpha);

  bool across() const { return layout_.mode == Mode::Horizontal || layout_.mode == Mode::DominantH; }

  // Window point -> pixel in `screen`. False if the point is not on a screen.
  bool map_point(int wx, int wy, int& screen, int& sx, int& sy) const;

  // Renderer output size, what map_point's coordinates are in. NOT uniformly
  // panel resolution: on the display-engine tier it's the DS-space canvas;
  // under scanline-tier rotation it's the presented (panel) size. For
  // drawing, ask canvas() instead.
  void output_size(int& w, int& h) const;

  // The whole output buffer for the frontend's own drawing (pause menu,
  // overlays), in panel pixels. Valid between begin_frame() and present();
  // draw after finish_views() so an inset doesn't land on top. On the
  // display-engine tier it's instead the overlay layer's own transparent
  // surface, valid whether or not that tier is scaling.
  struct CanvasView {
    u32* px;
    u32 pitch;
    int w, h;
  };

  bool canvas(CanvasView& out) const;
  // True on the scanline tiers and on the display-engine tier with its
  // overlay layer; false on SDL_Renderer, which has no buffer of its own.
  bool canvas_capable() const;

  // end_frame() in two halves: finish_views() copies insets into place,
  // present() puts it on screen. finish_views() is idempotent.
  void finish_views();
  void present();

  // After a present with no frame following (the pause menu): make sure the
  // scanout tier has put it on its way. See ScanoutOut::flush.
  void flush() {
    sync();
    if (gpu_) {
      gpu_->flush();
    } else if (out_) {
      out_->flush();
    }
  }

  // Where the frontend drew on the canvas this frame, so a scanout tier's
  // other buffers get it cleaned up too before reuse (an overlay isn't
  // repainted by the emulator, so it would otherwise persist as fragments).
  // Rects accumulate into one for the frame; passing nothing is harmless.
  void note_canvas_draw(int x, int y, int w, int h);

  void note_canvas_draw_all() { note_canvas_draw(0, 0, frame_w_, frame_h_); }

  SDL_Window* window() const { return win_; }

  u32 window_id() const { return win_ ? SDL_GetWindowID(win_) : 0; }

  // `direct`: the core scales straight into the window at `rect`. Otherwise
  // into side_[screen] (an inset or hidden screen needs its own target),
  // which end_frame() copies into place if `shown`.
  using View = frontend::View;

  static void place(const Layout& l, int w, int h, View out[SCREENS], IntScale snap = IntScale::Off) {
    frontend::place(l, w, h, out, snap);
  }

private:
  // One per sink; true when the window is ready to present through it.
  bool open_disp(bool linear, bool vsync, int rot);
  bool open_fbdev(bool vsync, int rot);
  bool open_kms(int rot);
  bool open_dmabuf(int rot);
  bool open_surface(int rot);
  bool open_surface_scaling(int rot); // Dmabuf and Surface's shared setup
  bool open_renderer(bool linear, bool vsync, int rot);
  void layout();
  void build_source_scale();           // display-engine tier w/ chunky: 1:1 run tables and source-side cell maps
  void build_scale();                  // pick up the window surface and rebuild the x-map
  bool out_size(int& w, int& h) const; // renderer output, or the surface in scaled mode (logical under rotation)

  bool rotated() const { return rot_ == 90 || rot_ == 270; } // logical and presented sizes differ

  // Points the frame at the logical staging buffer under rotation, clearing
  // what the last frame left; the presented buffer is kept for present().
  void take_frame(u32* px, u32 stride, int w, int h, int idx, Target out[SCREENS]);
  void rotate_out(u32* dst, u32 dst_pitch) const;
  void clear_margins(u32* px, u32 pitch, int w, int h) const;
  void targets(u32* px, u32 stride, int w, int h, Target out[SCREENS]);
  void blit_insets();

  SDL_Window* win_ = nullptr;
  SDL_Renderer* ren_ = nullptr;
  u32 texture_width_[SCREENS] = {SCREEN_W, SCREEN_W}, texture_height_[SCREENS] = {SCREEN_H, SCREEN_H};
  SDL_Texture* tex_[SCREENS] = {nullptr, nullptr};
  inline static const u32* hd_rules_next_[SCREENS] = {nullptr, nullptr}; // set_hd_rules()
  inline static const u32* hd_native_next_[SCREENS] = {nullptr, nullptr};
  inline static FrameCopier* copier_ = nullptr;                 // set_frame_copier()
  inline static u64 lane_wait_ns_ = 0;                          // take_lane_wait_ns()
  const u32* hd_rules_in_flight_[SCREENS] = {nullptr, nullptr}; // the packed ones of the frame draw_renderer() draws
  std::vector<u32> hd_packed_[SCREENS];                         // draw()'s, which has no lane to keep them in
  SDL_Texture* rules_tex_[SCREENS] = {nullptr, nullptr};
  bool rules_paired_[SCREENS] = {false, false};
  void hd_rules_upload(int screen); // before the screen's draw
  View views_[SCREENS] = {};
  int nviews_ = SCREENS;
  int only_screen_ = -1;
  Reading reading_ = Reading::Off;
  bool upper_panel_ = false; // dual-window: this window is the upper panel
  IntScale int_scale_ = IntScale::Off;
  int display_index_ = 0;
  bool fullscreen_ = false;
  int open_w_ = 0, open_h_ = 0; // window size when the scanout sink opened (settle_step)
  Layout layout_;
  u8 inset_alpha_ = 255;

  bool scaled_ = false;
  int rot_wanted_ = 0;          // set_rotation(); DS_ROTATE otherwise
  int rot_ = 0;                 // in effect on the scanline tiers
  int phys_w_ = 0, phys_h_ = 0; // the presented buffer's size (scaled_w_/h_ are logical)
  std::vector<u32> stage_;      // the logical frame under rotation
  u32* phys_px_ = nullptr;      // the presented buffer this frame, under rotation
  u32 phys_pitch_ = 0;
  Sink panel_ = Sink::Count, want_ = Sink::Count;
  Sink sink_ = Sink::Count;
  u8 disp_grid_ = 0;
  std::unique_ptr<DispOut> disp_; // display-engine tier; null otherwise
  bool chunky_ = false;
  double grid_strength_ = 0.0;
  int chunky_cell_ = 0;
  int disp_divisor_ = 1; // the divisor build_source_scale chose, restored after a page
  bool page_ = false;
  std::unique_ptr<ScanoutOut> out_; // tier 1; null on the surface tier
  bool gpu_wanted_ = false;
  GpuPresentMode gpu_mode_ = GpuPresentMode::Auto;
  std::unique_ptr<FramePresenter> gpu_; // a GPU presenter (on top of out_ for the import one); null: software
  bool try_gpu_present();               // after out_ opened: import its buffers, switch draw() over

  // One frame for gpu_, taken on this thread (the window's size, the views,
  // the overlay's rect) so it can be presented on another.
  struct GpuFrame {
    FramePresenter* p = nullptr;
    FramePresenter::View v[SCREENS];
    int n = 0;
    FramePresenter::Params params;
  };

  bool prepare_gpu(GpuFrame& f); // false: nothing to present (the presenter was lost)
  void draw_gpu(const u32* const fb[SCREENS]);
  void draw_renderer(const u32* const fb[SCREENS], u32 width, u32 height,
                     const bool* enhanced); // draw() without sync()
  u32* try_snapshot_buffer(const bool* sized, u32 width, u32 height);
  // On the present thread; sized[s]: screen s is width x height; tag: the frame's present tag. own: fb is this
  // window's private copy of the frame, which it may draw on (draw_scanout_async's stage, when no other window
  // reads it).
  void draw_scanout(u32* const fb[SCREENS], u32 width, u32 height, const bool* sized, int tag, bool own);
  void compose_canvas(const u32* const fb[SCREENS], u32 width, u32 height, const bool* sized, int lw, int lh);
  void present_frame(u32* frame, int lw, int lh, int tag, int native, bool filled = false);
  bool filter_frame(u32* px, int dp, const u32* frame, int lw, int lh); // screen_filter.h's copy, or false
  ScreenFilter filter_;                                                 // the present thread's (present_frame)
  u64 filter_frames_ = 0;                                               // DS_FILTER_DUMP's count
  bool view_coloured_[SCREENS] = {}; // compose_canvas(): the view's native rows already have the filter's colour
  std::vector<u32> filter_line_;     // one native row through the filter's colour
  u64 direct_frames_ = 0, direct_compose_ns_ = 0, direct_hook_ns_ = 0, direct_begin_ns_ = 0,
      direct_copy_ns_ = 0,                // DS_PRESENT_PROFILE
      direct_flip_ns_ = 0;                // DS_PRESENT_PROFILE: end_frame + issue
  std::vector<u32> canvas_, scratch_row_; // the logical frame the direct present composes, and a row of it
  std::vector<u16> scratch_map_, scratch_weight_;
  u64 canvas_sig_ = 0;           // the views the canvas was last cleared for
  bool direct_lost_ = false;     // said once: the tier gave no buffer
  int display_shown_ = 0;        // SDL display of the window, for the bridge's hook (read on the present thread)
  int prev_tag_ = 0;             // the previous frame's present tag (draw_scanout_async)
  bool ren_async_ = false;       // the renderer's GL context lives on the present thread
  int lane_ = 0;                 // ... that one (present_thread.h)
  void move_lane(int lane);      // hands the context over to another lane
  u64 frames_ = 0, dropped_ = 0; // frames handed to draw_renderer_async; not presented (lane busy)
  KmsFlips* flips_ = nullptr;    // KMSDRM: this window's page flips are read there (kms_flips.h)
  int flip_slot_ = -1;
  int present_tag_ = 0;   // set_present_tag(): for the next frame handed to draw*()
  int tag_in_flight_ = 0; // the tag of the frame draw_renderer() is swapping (set on its thread)
  mutable u64 job_ = 0;   // present thread ticket of this window's last frame; 0 once waited for
  u64 prof_frames_ = 0, prof_draw_ns_ = 0, prof_swap_ns_ = 0, prof_swap_max_ns_ = 0; // DS_PRESENT_PROFILE
  u64 prof_upload_ns_ = 0, prof_finish_ns_ = 0, prof_recreated_ = 0;
  void sync() const;            // wait for it
  SDL_Surface* surf_ = nullptr; // window surface; owned by SDL
  bool margins_dirty_ = true;
  u32 out_clean_ = 0; // scanout buffers (by index) whose letterbox is cleared
  // What the frontend drew on the canvas: this frame, and the last time each
  // buffer was used. More buffers than any tier keeps (drm 3, dmabuf 4).
  static constexpr int kMaxBufs = 8;
  mutable bool canvas_taken_ = false; // canvas() was handed out this frame (the overlay tier)
  SDL_Rect canvas_drawn_{0, 0, 0, 0};
  SDL_Rect canvas_prev_[kMaxBufs] = {};
  void clear_rect(u32* px, u32 pitch, int w, int h, const SDL_Rect& r) const;
  bool out_frame_ = false; // current begin_frame targeted the scanout tier
  int scaled_w_ = 0, scaled_h_ = 0;
  std::vector<u16> xrun_[SCREENS];       // per screen, 257 entries; see kern::scale_row
  std::vector<u16> xrun_plain_[SCREENS]; // the same before chunky's pair/cell rewrite
  std::vector<u8> seam_w_[SCREENS];  // per screen, 256 entries: box-filter weight of pixel s+1 in run s's last pixel
  std::vector<u16> lin_sx_[SCREENS]; // per screen, rect.w entries: bilinear source column per destination column
  std::vector<u8> lin_wx_[SCREENS];  // per screen, rect.w entries: weight of column lin_sx+1, 0..255
  ds::gpu::Gpu::CellMap cells_[SCREENS];    // chunky cell tables; x.cells == 0 when the pair path is in use
  std::vector<u32> side_[SCREENS];          // scaled pixels of a non-direct view
  std::vector<u32> src_side_[SCREENS];      // display-engine tier: the 1:1 scaler output per screen (effects_at_source)
  bool src_chunky_[SCREENS] = {true, true}; // chunky applies to this screen's view there
  u32* frame_px_ = nullptr;                 // the buffer begin_frame handed out, for end_frame's insets
  int frame_w_ = 0, frame_h_ = 0;           // ... and its size, for clipping an inset at the edge
  u32 frame_pitch_ = 0;
  bool insets_done_ = false; // finish_views() ran for this frame
};

} // namespace ds::sdl
