// SPDX-License-Identifier: GPL-3.0-or-later
// DSperate - Nintendo DS emulator. Copyright (C) 2026 DSperate contributors.
//
// The GPU present off the emulation thread: Display hands a frame's
// presenter work (Vulkan upload, dispatch, submit, fence, the sink's commit)
// to one thread on the aux core, and the emulation thread goes on to the next
// frame. What the present costs in kernel work (the driver's job submit, the
// compositor wakeup, the per-CPU kworker they queue) then lands on the aux
// core instead of the emulation thread's.
//
// RG DS: SDL KMSDRM windows each present on their own lane once their page
// flips are tracked (kms_flips.h): a swap there waits for that panel's
// previous flip, and the two panels' waits then overlap instead of adding up.
#pragma once
#include "frontend/sdl/screen_filter.h"
#include "core/host_cores.h"
#include "core/types.h"

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

#if defined(__linux__)
#include <pthread.h>
#include <sched.h>
#endif

namespace ds::sdl {

class PresentThread {
public:
  static constexpr int LANES = 2;

  // One per lane and process, started by the first post(). Lane 0 takes
  // every window's frame unless the window was moved to lane 1.
  static PresentThread& get(int lane = 0) {
    static PresentThread t0(0), t1(1);
    return lane ? t1 : t0;
  }

  ~PresentThread() {
    if (!thread_.joinable()) {
      return;
    }
    {
      std::lock_guard<std::mutex> lk(m_);
      quit_ = true;
    }
    cv_.notify_all();
    thread_.join();
  }

  // Queues `job` behind the ones already posted; returns its ticket.
  u64 post(std::function<void()> job) {
    std::lock_guard<std::mutex> lk(m_);
    if (!thread_.joinable()) {
      thread_ = std::thread([this] { loop(); });
    }
    jobs_.push_back(std::move(job));
    const u64 t = ++posted_;
    cv_.notify_all();
    return t;
  }

  // Blocks until the job with `ticket` (and every one before it) has run.
  void wait(u64 ticket) {
    if (!ticket) {
      return;
    }
    std::unique_lock<std::mutex> lk(m_);
    if (done_ >= ticket) {
      return;
    }
    const auto t0 = std::chrono::steady_clock::now();
    done_cv_.wait(lk, [&] { return done_ >= ticket; });
    const u64 ns = static_cast<u64>((std::chrono::steady_clock::now() - t0).count());
    wait_ns_ += ns;
    ++waits_;
    if (ns > 500'000) {
      ++long_waits_;
    }
  }

  // The job with `ticket` (and every one before it) has run; never blocks.
  bool done(u64 ticket) {
    std::lock_guard<std::mutex> lk(m_);
    return done_ >= ticket;
  }

  struct Stats {
    u64 jobs, job_ns, job_max_ns, waits, wait_ns, long_waits;
  };

  Stats stats() {
    std::lock_guard<std::mutex> lk(m_);
    return Stats{done_, job_ns_, job_max_ns_, waits_, wait_ns_, long_waits_};
  }

private:
  explicit PresentThread(int lane) : lane_(lane) {}

  bool split_placed_ = false; // the loop's: on engine A's core for a screen filter

  void loop() {
    name_current_thread(lane_ ? "present1" : "present");
    place_current_thread(ThreadRole::Aux);
#if defined(__linux__)
    // A normal task by default: it is off the frame's critical path, and an
    // RT thread would keep the kernel work a present queues on its core
    // (the kworker) waiting behind it. DS_PRESENT_RT=1 keeps the inherited policy.
    if (!std::getenv("DS_PRESENT_RT")) {
      sched_param z{};
      pthread_setschedparam(pthread_self(), SCHED_OTHER, &z);
    }
#endif
    std::unique_lock<std::mutex> lk(m_);
    for (;;) {
      cv_.wait(lk, [&] { return quit_ || !jobs_.empty(); });
      if (jobs_.empty()) {
        return; // quit, nothing left
      }
      std::function<void()> job = std::move(jobs_.front());
      jobs_.pop_front();
      lk.unlock();
      // RG DS: with a screen filter (screen_filter.h) each present works the filter out for its panel, and the two
      // together no longer fit the aux core beside the interrupts it takes (Mario Kart DS at 3x on the RG DS Plus,
      // 13 December 2026: CPU0 84% busy, CPU1 and CPU2 about 35%). The second lane moves to engine A's core then, at
      // normal priority; without a filter it stays where it was measured. DS_PRESENT_SPLIT=0 keeps it on aux.
      if (lane_) {
        static const bool split = !std::getenv("DS_PRESENT_SPLIT") || std::atoi(std::getenv("DS_PRESENT_SPLIT")) != 0;
        const bool want = split && ScreenFilter::selected() != 0;
        if (want != split_placed_) {
          split_placed_ = want;
          place_current_thread(want ? ThreadRole::EngineA : ThreadRole::Aux);
#if defined(__linux__)
          if (!std::getenv("DS_PRESENT_RT")) {
            sched_param z{};
            pthread_setschedparam(pthread_self(), SCHED_OTHER, &z);
          }
#endif
        }
      }
      const auto t0 = std::chrono::steady_clock::now();
      job();
      const u64 ns = static_cast<u64>((std::chrono::steady_clock::now() - t0).count());
      lk.lock();
      job_ns_ += ns;
      if (ns > job_max_ns_) {
        job_max_ns_ = ns;
      }
      ++done_;
      done_cv_.notify_all();
    }
  }

  const int lane_;
  std::thread thread_;
  std::mutex m_;
  std::condition_variable cv_, done_cv_;
  std::deque<std::function<void()>> jobs_;
  bool quit_ = false;
  u64 posted_ = 0, done_ = 0;
  u64 job_ns_ = 0, job_max_ns_ = 0, waits_ = 0, wait_ns_ = 0, long_waits_ = 0;
};

} // namespace ds::sdl
