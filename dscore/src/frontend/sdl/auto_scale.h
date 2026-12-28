// SPDX-License-Identifier: GPL-3.0-or-later
// RG DS: 3D resolution on Automatic. From what each half second lost and how hard the GPU worked, whether the 3D goes
// a step down or up. The rules are the 3DS engine's (tools/tanuki3ds/rgds-autoscale.patch), but for the GPU's load. No
// clock, files or Vulkan in here (tests/auto_scale_test.cpp).
//
// Here the 3D (Vulkan) and the picture's pass (GL, HD 2D) are two clients of the GPU, and the driver counts a job from
// the moment it is queued behind the other's: the sum went to 1.4 in a race that lost nothing (RG DS Plus, 25 December
// 2026). So the sum can only say that the GPU is NOT the limit. A step up goes by the busier client, which grew about
// as the scale does and not as its square (Mario Kart: 0.28 at 2x, 0.44 at 4x).
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace ds::sdl {

class AutoScale {
public:
  static constexpr int kWindows = 6;
  // Resolutions in halves of the DS's own (rgds::half_units): 2x, 2.5x, 3x and 4x. 5x is left to the player: it does
  // not hold 60 fps with HD 2D.
  static constexpr int kLadder[] = {4, 5, 6, 8};
  static constexpr int kFloor = 4, kTop = 8;

  struct Sample {
    int halves = kFloor;      // the resolution now
    int frames = 0;           // frames with high-resolution 3D in this window
    int lost = 0;             // of those, late ones and ones a screen did not show
    double gpu_load = -1;     // all clients', 1 or more when they queue; below 0 unknown
    double gpu_top = 0;       // the busiest client's part of it
    bool quiet = false;       // a change would not be seen
    bool room = true;         // memory for a larger one
    bool busy = false;        // fast forward, a network session, native 3D for now: says nothing about the resolution
    std::uint64_t now_ms = 0; // since any fixed moment
  };

  AutoScale() = default;

  // `plus`: the RG DS Plus, whose 1024x768 panels take 4x whole. There 3x costs the GPU as much as 4x (1.29 against
  // 1.04 in the same race), so it is no step on the way.
  // `first`: nothing is known of the game yet, so it climbs while it is played, until a first step down.
  AutoScale(int start, int ceiling, std::uint64_t now_ms, bool first, bool plus = false)
      : halves_(start), ceiling_(ceiling), top_(ceiling), plus_(plus), eager_(first), started_(now_ms) {}

  // The ladder's step for a stored value; kFloor for one that is not on it.
  static int on_ladder(int halves) {
    return std::find(std::begin(kLadder), std::end(kLadder), halves) != std::end(kLadder) ? halves : kFloor;
  }

  // Once per window. 0 keeps the resolution, else the new one.
  int step(const Sample& s) {
    if (s.halves != halves_) { // the last answer was only logged, or there was no memory for it
      halves_ = s.halves;
      before_ = 0;
      back_ = climbed_ = fell_ = false;
      rest_ = s.now_ms + 5 * 60000; // asking again soon would only hold the game up
    }
    if (s.gpu_load < 0 || s.busy || s.now_ms - started_ < 5000) {
      return 0;
    }
    if (s.frames > 0) {
      remember(s);
    }
    // On trial since the first step down that has not helped yet, however many followed it.
    if (before_ && !back_ && windows_ >= kWindows) {
      if (mean(loss_) * 3 <= before_loss_ * 2) {
        before_ = 0;
      } else if (mean(load_) < 0.85) {
        back_ = true;
      } // else the GPU is still far over its limit: the next step down is judged
    }
    // One picture in seven gone for a whole second is seen at once: no waiting for the rest of the windows.
    bool bad = windows_ >= 2;
    for (int i = 1; bad && i <= 2; ++i) {
      const int n = (windows_ - i) % kWindows;
      bad = loss_[n] >= 0.14 && load_[n] >= 0.85;
    }
    // ... and when the step down before this one leaves it so, the next does not wait the ten seconds out.
    if (s.now_ms < rest_ && !(bad && fell_ && s.now_ms + 7000 >= rest_)) {
      return 0;
    }
    if (back_ && s.now_ms >= rest_) {
      if (!s.quiet) {
        return 0;
      }
      change(before_, s.now_ms);
      rest_ = s.now_ms + (std::uint64_t{5 * 60000} << std::min(backs_++, 3)); // 5 minutes, at last 40
      before_ = 0;
      back_ = false;
      return halves_;
    }
    int down = 0, up = 0, slow = 0;
    for (const int step : kLadder) {
      if (plus_ && step == 6) {
        continue;
      }
      if (step < halves_) {
        down = step;
      } else if (step > halves_ && step <= top_ && !up) {
        up = step;
      }
    }
    for (int i = 0; i < std::min(kWindows, windows_); ++i) {
      slow += loss_[i] >= 0.04 && load_[i] >= 0.85;
    }
    if (down && (slow >= 4 || bad)) {
      if (climbed_ && ++falls_ >= 3) {
        top_ = down; // a step up too far for the third time: not up there again in this run
      }
      climbed_ = eager_ = false;
      if (!before_) {
        before_ = halves_;
        before_loss_ = mean(loss_);
      }
      change(down, s.now_ms);
      fell_ = true;
      return down;
    }
    if (up && s.now_ms >= rest_ && s.room && !s.lost && (eager_ ? calm_ >= 20 : s.quiet && calm_ >= calm_wait_) &&
        top_load_ * up / halves_ < 0.8 && rest_load_ + top_load_ * up / halves_ < 1.5) {
      if (!eager_) {
        calm_wait_ = calm_wait_ < 600 ? calm_wait_ * 2 : 1200; // 30 s, then twice as long, 10 minutes at most
      }
      climbed_ = true;
      return change(up, s.now_ms);
    }
    return 0;
  }

  int settled() const { return back_ ? before_ : halves_; }

  // What the next start of this game should begin with, where `old` is what the last run left (0: none). 0: this run
  // says nothing about the game, leave it.
  int learned(int old) const {
    const int halves = settled();
    if (heard_ < 120) { // a minute
      return 0;
    }
    // held down by the ceiling, not by the game
    return halves == ceiling_ && ceiling_ < kTop && (!old || old > halves) ? 0 : halves;
  }

  bool eager() const { return eager_; }

private:
  double mean(const double (&v)[kWindows]) const {
    const int n = std::min(kWindows, windows_);
    double sum = 0;
    for (int i = 0; i < n; ++i) {
      sum += v[i];
    }
    return n ? sum / n : 0;
  }

  static void follow(double& kept, double now) { // quick to rise, slow to fall
    kept = now > kept ? now : kept + (now - kept) / 8;
  }

  void remember(const Sample& s) {
    const int i = windows_++ % kWindows;
    ++heard_;
    loss_[i] = double(s.lost) / s.frames;
    load_[i] = s.gpu_load;
    follow(top_load_, s.gpu_top);
    follow(rest_load_, s.gpu_load - s.gpu_top);
    ++calm_;
    calm_lost_ += s.lost;
    calm_frames_ += s.frames;
    if (calm_lost_ * 100 >= calm_frames_) {
      calm_ = calm_lost_ = calm_frames_ = 0;
    }
  }

  int change(int halves, std::uint64_t now_ms) {
    halves_ = halves;
    fell_ = false;
    rest_ = now_ms + 10000;
    windows_ = calm_ = calm_lost_ = calm_frames_ = 0;
    top_load_ = rest_load_ = 0;
    return halves;
  }

  int halves_ = kFloor, ceiling_ = kTop, top_ = kTop;
  bool plus_ = false;
  bool fell_ = false;                    // the last change was a step down
  bool eager_ = false, climbed_ = false; // climbed: the last change was a step up
  bool back_ = false; // the step down gave the GPU room and did not help: `before` again at a quiet moment
  int before_ = 0;    // on trial: the resolution before the last step down, 0 none
  double before_loss_ = 0;
  int falls_ = 0, backs_ = 0;
  int heard_ = 0;                                                   // windows with 3D in the whole run
  int windows_ = 0;                                                 // of those, since the last change
  int calm_ = 0, calm_wait_ = 60, calm_lost_ = 0, calm_frames_ = 0; // windows without losses, and how many up needs
  std::uint64_t started_ = 0, rest_ = 0;
  double loss_[kWindows] = {}, load_[kWindows] = {}, top_load_ = 0, rest_load_ = 0;
};

// The GPU's work for this process, summed over its clients in /proc/self/fdinfo (Vulkan and GL are one each).
struct GpuUse {
  int clients = 0;
  std::uint64_t client[8] = {};
  std::uint64_t ns[8][2] = {}, cycles[8][2] = {}; // per client: fragment; vertex and tiler
  std::uint64_t clock = 0;                        // Hz, the highest the GPU has

  // One file of fdinfo. False: not a GPU client with counters (they are there only while the driver's `profiling`
  // holds 1), or one already in.
  bool add(const char* text) {
    std::uint64_t id, t[2], c[2];
    if (!field(text, "drm-client-id:", id) || !field(text, "drm-engine-fragment:", t[0]) ||
        !field(text, "drm-engine-vertex-tiler:", t[1]) || !field(text, "drm-cycles-fragment:", c[0]) ||
        !field(text, "drm-cycles-vertex-tiler:", c[1])) {
      return false;
    }
    field(text, "drm-maxfreq-fragment:", clock);
    if (clients == 8 || std::find(client, client + clients, id) != client + clients) {
      return false;
    }
    std::copy(t, t + 2, ns[clients]);
    std::copy(c, c + 2, cycles[clients]);
    client[clients++] = id;
    return true;
  }

  struct Load {
    double all = -1, top = 0; // every client's, and the busiest one's
  };

  // The load since `before`, below 0 without a signal. Of a client's two engines, which run side by side, the busier
  // counts. While pictures are lost the clock is as high as heat and the power mode let it go, and the share of time
  // counts; otherwise it may be low because there is little to do, and the share of the cycles it could reach says
  // how much room is left.
  Load load(const GpuUse& before, double seconds, bool losing) const {
    Load out;
    if (!before.clients || before.clients != clients || !clock || seconds <= 0) {
      return out;
    }
    bool counted = false;
    double all = 0;
    for (int n = 0; n < clients; ++n) {
      counted |= cycles[n][0] != 0;
      double part = 0;
      for (int i = 0; i < 2; ++i) {
        part = std::max(part, losing ? double(ns[n][i] - before.ns[n][i]) / 1e9
                                     : double(cycles[n][i] - before.cycles[n][i]) / double(clock));
      }
      all += part / seconds;
      out.top = std::max(out.top, part / seconds);
    }
    out.all = counted ? all : -1;
    return out;
  }

private:
  static bool field(const char* text, const char* key, std::uint64_t& value) {
    const char* at = std::strstr(text, key);
    if (at) {
      value = std::strtoull(at + std::strlen(key), nullptr, 10);
    }
    return at != nullptr;
  }
};

} // namespace ds::sdl
