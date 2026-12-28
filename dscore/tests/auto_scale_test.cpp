// SPDX-License-Identifier: GPL-3.0-or-later
// A handheld in miniature: a scene costs the GPU and the CPU so much, the resolution decides how many pictures come
// out, and AutoScale decides the resolution.
#include "check.h"
#include "frontend/sdl/auto_scale.h"

#include <cmath>
#include <cstdio>

using ds::sdl::AutoScale;
using ds::sdl::GpuUse;
using std::uint64_t;

namespace {
struct Sim {
  AutoScale rules;
  AutoScale::Sample s;
  double gpu = 0;  // load at 2x, 1 = all of it; above that pictures are lost
  double cpu = 0;  // share of the pictures the CPU loses whatever the resolution
  double pass = 0; // the other client's load, the same at every resolution, and counted again when it queues
  bool deaf = false, stuck = false, fell = false;
  int frames = 30, changes = 0, ups = 0, ceiling;
  uint64_t changed_at = 0;

  explicit Sim(int start, int top = 8, bool first = false, bool plus = false)
      : rules(start, top, 1000, first, plus), ceiling(top) {
    s.halves = start;
    s.now_ms = 1000;
  }

  int window() {
    const double want = gpu * s.halves * s.halves / 16;
    s.now_ms += 500;
    s.frames = frames;
    s.gpu_top = std::min(want, 1.0);
    s.gpu_load = deaf ? -1 : s.gpu_top + pass;
    const double kept = std::min(want > 1 ? 1 / want : 1.0, 1 - cpu);
    s.lost = int(std::lround(frames * (1 - kept)));
    const bool eager = rules.eager();
    const int next = rules.step(s);
    if (!next) {
      return 0;
    }
    CHECK(next != s.halves && next == AutoScale::on_ladder(next) && next <= ceiling);
    CHECK(!changes || s.now_ms - changed_at >= (next < s.halves && fell ? 3000u : 10000u));
    fell = next < s.halves;
    CHECK(next < s.halves || ((s.quiet || eager) && s.room));
    CHECK(!deaf && !s.busy);
    ++changes;
    ups += next > s.halves;
    changed_at = s.now_ms;
    if (!stuck) {
      s.halves = next;
    }
    return next;
  }

  int seconds(int n) {
    const int before = changes;
    for (int i = 0; i < n * 2; ++i) {
      window();
    }
    return changes - before;
  }

  // The menu over the game: no frames, and its own light load.
  int menu(int n) {
    const double game = gpu;
    s.quiet = true;
    frames = 0;
    gpu = 0.01;
    const int made = seconds(n);
    s.quiet = false;
    frames = 30;
    gpu = game;
    return made;
  }
};
}

int main() {
  { // What works stays.
    Sim t(6);
    t.gpu = 0.3;
    CHECK(t.seconds(1200) == 0 && t.menu(60) == 0 && t.rules.settled() == 6);
  }
  { // Too heavy at 4x (1.4), not at 3x (0.79): one step, not in the first seconds, and no way back up.
    Sim t(8);
    t.gpu = 0.35;
    CHECK(t.seconds(5) == 0 && t.seconds(5) == 1 && t.s.halves == 6);
    CHECK(t.seconds(1200) == 0 && t.menu(5) == 0 && t.rules.settled() == 6);
  }
  { // Down to 2x and never below it: from there the native 3D is adaptive_res.h's.
    Sim t(8);
    t.gpu = 3;
    CHECK(t.seconds(14) == 3 && t.s.halves == 4 && t.seconds(1200) == 0 && t.rules.learned(8) == 4);
  }
  { // Three slow windows of six, or one bad one, are a hitch and not a reason.
    Sim t(6);
    for (int i = 0; i < 300; ++i) {
      t.gpu = i % 6 < 3 ? 0.5 : 0.1;
      CHECK(!t.window());
    }
    Sim u(6);
    for (int i = 0; i < 300; ++i) {
      u.gpu = i % 2 ? 0.7 : 0.1;
      CHECK(!u.window());
    }
  }
  { // The CPU loses the pictures: the resolution is not to blame.
    Sim t(6);
    t.gpu = 0.2;
    t.cpu = 0.3;
    CHECK(t.seconds(600) == 0 && t.menu(10) == 0);
  }
  { // Both are busy: one try, back unseen when it does not help, then five minutes of peace.
    Sim t(6);
    t.gpu = 0.46; // 1.04 at 3x, 0.72 at 2.5x
    t.cpu = 0.3;
    CHECK(t.seconds(15) == 1 && t.s.halves == 5);
    CHECK(t.seconds(60) == 0 && t.rules.settled() == 6);
    CHECK(t.menu(2) == 1 && t.s.halves == 6);
    CHECK(t.seconds(290) == 0 && t.seconds(20) == 1 && t.s.halves == 5);
  }
  { // A lighter scene: up in the menu only, one step at a time, each after twice the wait.
    Sim t(4);
    t.gpu = 0.1;
    CHECK(t.seconds(35) == 0 && t.menu(1) == 1 && t.s.halves == 5);
    CHECK(t.seconds(50) == 0 && t.menu(1) == 0 && t.seconds(15) == 0 && t.menu(1) == 1 && t.s.halves == 6);
    CHECK(t.seconds(125) == 0 && t.menu(1) == 1 && t.s.halves == 8);
    CHECK(t.seconds(1300) == 0 && t.menu(30) == 0);
    Sim close(6); // 0.63 at 3x: too close to go to 4x
    close.gpu = 0.28;
    CHECK(close.seconds(600) == 0 && close.menu(30) == 0);
    Sim alone(4); // the menu, or a screen without 3D, is no proof that the game is light
    alone.gpu = 0.1;
    alone.seconds(20);
    CHECK(alone.menu(300) == 0);
  }
  { // A game's first run climbs while it is played, until a first step down.
    Sim t(4, 8, true);
    t.gpu = 0.18;
    CHECK(t.seconds(50) == 3 && t.s.halves == 8);
    t.gpu = 0.35;
    CHECK(t.seconds(20) == 1 && t.s.halves == 6 && !t.rules.eager());
    t.gpu = 0.05;
    CHECK(t.seconds(120) == 0);
    Sim full(4, 8, true);
    full.gpu = 0.05;
    full.s.room = false;
    CHECK(full.seconds(120) == 0);
    Sim held(4, 5, true); // Battery saver's ceiling
    held.gpu = 0.05;
    CHECK(held.seconds(120) == 1 && held.s.halves == 5);
  }
  { // What the next start begins with.
    Sim t(6);
    t.seconds(50);
    CHECK(!t.rules.learned(0));
    t.seconds(20);
    CHECK(t.rules.learned(0) == 6);
    Sim held(5, 5); // the ceiling says nothing about the game, unless it was below that before
    held.seconds(100);
    CHECK(!held.rules.learned(8) && !held.rules.learned(0) && held.rules.learned(4) == 5);
    CHECK(AutoScale::on_ladder(7) == 4 && AutoScale::on_ladder(8) == 8 && AutoScale::on_ladder(0) == 4);
  }
  { // A menu opened every 20 s between a light and a heavy scene: three steps up to the same place at most.
    Sim t(8);
    for (int i = 0; i < 3 * 60 * 6; ++i) {
      t.gpu = i / 6 % 2 ? 0.1 : 0.35;
      t.seconds(20);
      t.menu(2);
    }
    CHECK(t.ups && t.ups <= 3 && t.changes - t.ups <= 4);
  }
  { // HD 2D on the RG DS Plus: two clients that queue behind each other read 1.1 and lose nothing. Up to 4x it goes.
    Sim t(4, 8, true);
    t.gpu = 0.12;
    t.pass = 0.55;
    CHECK(t.seconds(50) == 3 && t.s.halves == 8 && t.seconds(600) == 0);
    Sim full(6, 8, true); // hardly room beside the other client
    full.gpu = 0.12;
    full.pass = 1.2;
    CHECK(full.seconds(600) == 0);
    Sim plus(4, 8, true, true); // 3x is no step there, either way
    plus.gpu = 0.12;
    plus.pass = 0.55;
    CHECK(plus.seconds(50) == 2 && plus.s.halves == 8);
    plus.gpu = 0.3;
    CHECK(plus.seconds(20) == 1 && plus.s.halves == 5);
  }
  { // The CPU loses pictures while the clients queue: down without help, then back to where that began.
    Sim t(8);
    t.gpu = 0.1;
    t.pass = 0.7;
    t.cpu = 0.3;
    CHECK(t.seconds(30) >= 1 && t.s.halves < 8);
    t.pass = 0.4;
    CHECK(t.seconds(10) == 0 && t.menu(12) == 1 && t.s.halves == 8);
  }
  { // Fast forward, a network session, no counters: nothing changes.
    for (int kind = 0; kind < 2; ++kind) {
      Sim t(8);
      t.gpu = 0.5;
      t.deaf = kind == 0;
      t.s.busy = kind == 1;
      t.s.quiet = true;
      CHECK(t.seconds(1200) == 0 && t.s.halves == 8 && !t.rules.learned(0));
    }
  }
  { // A change that never happens is not asked for again for five minutes.
    Sim t(8);
    t.gpu = 0.5;
    t.stuck = true;
    CHECK(t.seconds(600) == 2 && t.rules.settled() == 8);
  }
  { // The driver's counters.
    const auto text = [](char (&out)[1024], int id, unsigned long long f_ns, unsigned long long f_c,
                         unsigned long long v_ns, unsigned long long v_c) {
      std::snprintf(out, sizeof out,
                    "pos:\t0\ndrm-driver:\tpanfrost\ndrm-client-id:\t%d\ndrm-engine-fragment:\t%llu ns\n"
                    "drm-cycles-fragment:\t%llu\ndrm-maxfreq-fragment:\t800000000 Hz\n"
                    "drm-engine-vertex-tiler:\t%llu ns\ndrm-cycles-vertex-tiler:\t%llu\n",
                    id, f_ns, f_c, v_ns, v_c);
    };
    char one[1024], two[1024];
    GpuUse a, b, none, still;
    text(one, 7, 1000000000, 400000000, 100000000, 40000000);
    text(two, 9, 0, 0, 0, 0);
    CHECK(a.add(one) && !a.add(one) && a.add(two));
    text(one, 7, 1450000000, 580000000, 200000000, 80000000); // half a second later: 450 ms at half the clock
    CHECK(b.add(one) && b.add(two));
    CHECK(std::fabs(b.load(a, 0.5, true).all - 0.9) < 0.001 && std::fabs(b.load(a, 0.5, false).top - 0.45) < 0.001);
    CHECK(!none.add("drm-driver:\tpanfrost\ndrm-client-id:\t7\n") && !none.add("pos:\t0\n"));
    CHECK(none.load(none, 0.5, true).all < 0 && a.load(none, 0.5, true).all < 0);
    still.add(two);
    CHECK(still.load(still, 0.5, true).all < 0);
  }
  std::printf("auto scale ok\n");
  return 0;
}
