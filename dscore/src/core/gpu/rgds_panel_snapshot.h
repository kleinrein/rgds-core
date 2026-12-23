// SPDX-License-Identifier: GPL-3.0-or-later
// RG DS: the present's copy of the finished enhanced panels, made on a helper thread instead of the emulation
// thread.
//
// The frontend's present thread draws a frame while the next one is being composed into the same panels, so it
// works from a copy. Copying both 640x480 panels on the emulation thread cost 1.5 ms of its frame at 3x in the
// Mario Kart DS line-up (measured on the RG DS, 9 December 2026), where the frame has no slack. Here the copy runs
// on the aux core, top to bottom, and publishes how far it has read; anything about to write panel rows of the
// next frame first waits until the copy is past them (gate). The copy reads a row in about a microsecond and the
// next frame writes a row about every 25 microseconds, so the wait is nearly always nothing.
#pragma once

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#if defined(__linux__)
#include <pthread.h>
#include <sched.h>
#endif
#include "core/host_cores.h"
#include "core/types.h"

namespace ds::gpu {

class PanelSnapshot {
public:
  static constexpr int kScreens = 2;

  PanelSnapshot(u32 rows, u32 pitch) : rows_(rows), pitch_(pitch) {
    for (auto& r : read_) {
      r.store(rows, std::memory_order_relaxed);
    }
  }

  PanelSnapshot(const PanelSnapshot&) = delete;
  PanelSnapshot& operator=(const PanelSnapshot&) = delete;

  ~PanelSnapshot() {
    {
      std::lock_guard<std::mutex> lk(m_);
      quit_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) {
      thread_.join();
    }
  }

  // Copies each non-null src[s] (rows x pitch words) into dst[s], on the copier thread. The source must be complete
  // (the frame's composition joined); its next writes go through gate(). Returns the ticket wait() takes. Each screen
  // is a copy of its own: the two panels' present threads start theirs separately and neither waits on the other.
  u64 start(u32* const dst[kScreens], const u32* const src[kScreens]) {
    std::unique_lock<std::mutex> lk(m_);
    u64 ticket = 0;
    for (int s = 0; s < kScreens; ++s) {
      if (!src[s]) {
        continue;
      }
      // One copy of a screen at a time: its previous one is long done by now (well under a millisecond).
      cv_.wait(lk, [&] { return done_[s] == posted_[s]; });
      dst_[s] = dst[s];
      src_[s] = src[s];
      read_[s].store(0, std::memory_order_release);
      ticket |= (++posted_[s] & 0xFFFFFFFFull) << (32 * s);
    }
    if (!ticket) {
      return 0;
    }
    if (!thread_.joinable()) {
      thread_ = std::thread([this] { loop(); });
    }
    lk.unlock();
    cv_.notify_all();
    return ticket;
  }

  // Until the copies of this ticket are complete (the present thread, before it reads the copy).
  void wait(u64 ticket) {
    if (!ticket) {
      return;
    }
    std::unique_lock<std::mutex> lk(m_);
    cv_.wait(lk, [&] {
      for (int s = 0; s < kScreens; ++s) {
        const u32 t = static_cast<u32>(ticket >> (32 * s));
        if (t && static_cast<u32>(done_[s]) < t) {
          return false;
        }
      }
      return true;
    });
  }

  void wait_all() {
    std::unique_lock<std::mutex> lk(m_);
    cv_.wait(lk, [&] { return done_[0] == posted_[0] && done_[1] == posted_[1]; });
  }

  // Panels of another size; only after wait_all(), with no writer at the gate.
  void resize(u32 rows, u32 pitch) {
    std::lock_guard<std::mutex> lk(m_);
    rows_ = rows;
    pitch_ = pitch;
    for (auto& r : read_) {
      r.store(rows, std::memory_order_relaxed);
    }
  }

  // Before writing rows below y1 of screen s: until the copy has read them.
  void gate(int s, u32 y1) {
    while (read_[s].load(std::memory_order_acquire) < y1) {
#if defined(__linux__)
      sched_yield();
#else
      std::this_thread::yield();
#endif
    }
  }

private:
  void loop() {
    name_current_thread("panel-copy");
    // The aux core, at normal priority: the compose helper there waits on this copy, and yields to it.
    place_current_thread(ThreadRole::Aux);
#if defined(__linux__)
    sched_param normal{};
    pthread_setschedparam(pthread_self(), SCHED_OTHER, &normal);
#endif
    std::unique_lock<std::mutex> lk(m_);
    for (;;) {
      cv_.wait(lk, [&] { return quit_ || posted_[0] > done_[0] || posted_[1] > done_[1]; });
      if (quit_) {
        return;
      }
      u64 ticket[kScreens];
      u32* dst[kScreens];
      const u32* src[kScreens];
      for (int s = 0; s < kScreens; ++s) {
        const bool due = posted_[s] > done_[s];
        ticket[s] = posted_[s];
        dst[s] = due ? dst_[s] : nullptr;
        src[s] = due ? src_[s] : nullptr;
      }
      lk.unlock();
      // The screens due a band at a time, top down, so writers of either screen's top rows are let go first.
      constexpr u32 kBand = 16;
      for (u32 y = 0; y < rows_; y += kBand) {
        const u32 n = std::min(kBand, rows_ - y);
        for (int s = 0; s < kScreens; ++s) {
          if (src[s]) {
            std::memcpy(dst[s] + size_t{y} * pitch_, src[s] + size_t{y} * pitch_, sizeof(u32) * pitch_ * n);
            read_[s].store(y + n, std::memory_order_release);
          }
        }
      }
      lk.lock();
      for (int s = 0; s < kScreens; ++s) {
        if (src[s]) {
          done_[s] = ticket[s];
        }
      }
      cv_.notify_all();
    }
  }

  u32 rows_, pitch_;                // changed by resize(), while the copier is idle
  std::atomic<u32> read_[kScreens]; // rows of the source the screen's current copy has read (rows_ when none runs)
  std::mutex m_;
  std::condition_variable cv_;
  u64 posted_[kScreens] = {}, done_[kScreens] = {};
  bool quit_ = false;
  u32* dst_[kScreens] = {};
  const u32* src_[kScreens] = {};
  std::thread thread_;
};

} // namespace ds::gpu
