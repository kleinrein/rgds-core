// SPDX-License-Identifier: GPL-3.0-or-later
// DSperate - Nintendo DS emulator. Copyright (C) 2026 DSperate contributors.
#include "net/twin_mp.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

namespace ds::net {

namespace {
constexpr u32 kMagic = 0x4E495754; // "TWIN"
constexpr u32 kSlots = 512;
constexpr u32 kMaxLen = 2048 + 64;
constexpr u32 kDropped = 0xFFFFFFFFu; // a slot the reader has thrown away in place
constexpr u64 kGone = ~u64(0);        // a clock that will never hold anyone up again
constexpr double kTicksPerUs = 67.027964;

// DS_TWIN_JITTER_US=N (tests): now and then a random pause of up to N us in sends and clock updates, so a
// session whose result depends on the machine's timing shows it as differing hashes between runs.
void jitter() {
  static const int max_us = std::getenv("DS_TWIN_JITTER_US") ? std::atoi(std::getenv("DS_TWIN_JITTER_US")) : 0;
  if (max_us <= 0) {
    return;
  }
  static thread_local unsigned seed = static_cast<unsigned>(::getpid()) * 2654435761u;
  seed = seed * 1103515245u + 12345u;
  if ((seed >> 16) % 4 == 0) {
    ::usleep((seed >> 8) % static_cast<unsigned>(max_us));
  }
}

// DS_TWIN_LOG=1: one line a message sent or taken, with this console's game time (what a diff between two runs
// of a session, or between the two roles, is made of).
bool logging() {
  static const bool on = std::getenv("DS_TWIN_LOG") != nullptr;
  return on;
}

int popcount16(u16 v) {
  int n = 0;
  for (; v; v &= static_cast<u16>(v - 1)) {
    ++n;
  }
  return n;
}
} // namespace

struct TwinMp::Msg {
  u64 at = 0;        // the sender's game time when it was sent
  u64 timestamp = 0; // the DS's own microsecond stamp, passed through
  u32 type = 0;      // LanMp's: 0 frame, 1 CMD, 2 | aid << 16 reply, 3 ack
  u32 len = 0;
  u8 data[kMaxLen];
};

struct TwinMp::Block {
  std::atomic<u32> magic;
  std::atomic<u32> gone[2];  // set by a side as it ends: the other must not wait for it
  std::atomic<u64> clock[2]; // each side's promise: no message from it will carry an earlier `at`

  struct Ring {
    std::atomic<u64> head; // next to read (the reader's)
    std::atomic<u64> tail; // next to write (the writer's)
    Msg slot[kSlots];
  } ring[2]; // ring[i] carries side i's sends
};

TwinMp::TwinMp(const std::string& path, bool host, std::function<u64()> now, int wait_ms)
    : host_(host), now_(std::move(now)), me_(host ? 0 : 1) {
  if (const char* e = std::getenv("DS_TWIN_LEAD_US"); e && std::atoi(e) > 0) {
    kLead = static_cast<u64>(std::atoi(e) * kTicksPerUs);
  }
  shm_size_ = sizeof(Block);
  int fd = -1;
  if (host) {
    fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0600);
    if (fd < 0 || ::ftruncate(fd, static_cast<off_t>(shm_size_)) != 0) {
      err_ = "cannot make " + path;
      if (fd >= 0) {
        ::close(fd);
      }
      return;
    }
  } else {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(wait_ms);
    for (;;) {
      struct stat st{};
      fd = ::open(path.c_str(), O_RDWR);
      if (fd >= 0 && ::fstat(fd, &st) == 0 && static_cast<size_t>(st.st_size) >= shm_size_) {
        break;
      }
      if (fd >= 0) {
        ::close(fd);
      }
      fd = -1;
      if (std::chrono::steady_clock::now() >= deadline) {
        err_ = "no twin host at " + path;
        return;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
  }
  void* p = ::mmap(nullptr, shm_size_, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  ::close(fd);
  if (p == MAP_FAILED) {
    err_ = "cannot map " + path;
    return;
  }
  auto* b = static_cast<Block*>(p);
  if (host) {
    for (int i = 0; i < 2; ++i) {
      b->clock[i].store(0, std::memory_order_relaxed);
      b->gone[i].store(0, std::memory_order_relaxed);
      b->ring[i].head.store(0, std::memory_order_relaxed);
      b->ring[i].tail.store(0, std::memory_order_relaxed);
    }
    b->magic.store(kMagic, std::memory_order_release);
  } else {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(wait_ms);
    while (b->magic.load(std::memory_order_acquire) != kMagic) {
      if (std::chrono::steady_clock::now() >= deadline) {
        ::munmap(p, shm_size_);
        err_ = "twin block at " + path + " never became ready";
        return;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  }
  shm_ = b;
}

TwinMp::~TwinMp() {
  if (!shm_) {
    return;
  }
  leave();
  ::munmap(shm_, shm_size_);
}

// A wait that has seen the other's clock stand still for patience_ms_ (0: never) says so: a console that is alive
// but stuck (its handheld's partner went without a word) is as good as gone to the one waiting for it.
struct TwinMp::Patience {
  TwinMp& m;
  int other;
  u64 seen;
  std::chrono::steady_clock::time_point since = std::chrono::steady_clock::now();

  Patience(TwinMp& mp, int o) : m(mp), other(o), seen(mp.shm_->clock[o].load(std::memory_order_relaxed)) {}

  bool spent() {
    const u64 c = m.shm_->clock[other].load(std::memory_order_acquire);
    const auto now = std::chrono::steady_clock::now();
    if (c != seen) {
      seen = c;
      since = now;
    }
    return m.patience_ms_ > 0 && now - since > std::chrono::milliseconds(m.patience_ms_);
  }
};

void TwinMp::leave() {
  if (!shm_) {
    return;
  }
  shm_->clock[me_].store(kGone, std::memory_order_release); // the other must not wait for a console that left
  shm_->gone[me_].store(1, std::memory_order_release);
}

void TwinMp::mark_peer_gone() {
  peer_gone_ = true;
  if (shm_) {
    shm_->clock[1 - me_].store(kGone, std::memory_order_release);
  }
}

bool TwinMp::peer_gone() {
  if (peer_gone_ || !shm_) {
    return true;
  }
  if (shm_->gone[1 - me_].load(std::memory_order_acquire)) {
    peer_gone_ = true;
  }
  return peer_gone_;
}

void TwinMp::publish() {
  if (!shm_) {
    return;
  }
  jitter();
  const u64 t = now_();
  u64 cur = shm_->clock[me_].load(std::memory_order_relaxed);
  if (t > cur) {
    shm_->clock[me_].store(t, std::memory_order_release);
  }
}

void TwinMp::wait_for(u64 t) {
  const int other = 1 - me_;
  if (shm_->clock[other].load(std::memory_order_acquire) >= t) {
    return;
  }
  ++waits_;
  const auto t0 = std::chrono::steady_clock::now();
  auto next_check = t0 + std::chrono::milliseconds(20);
  Patience patience(*this, other);
  for (unsigned spin = 0; shm_->clock[other].load(std::memory_order_acquire) < t; ++spin) {
    if (spin < 4000) {
      continue;
    }
    // Spinning is for the short waits of play; a longer one (a menu open on the other side, it stopped) yields and
    // then sleeps, so a console that is only paused costs nothing to wait for and a dead one is noticed.
    if (spin < 40000) {
      std::this_thread::yield();
    } else {
      ::usleep(500);
    }
    if (std::chrono::steady_clock::now() >= next_check) {
      next_check += std::chrono::milliseconds(20);
      if (peer_gone() || (alive_ && !alive_()) || patience.spent()) {
        mark_peer_gone();
        break;
      }
    }
  }
  wait_ns_ += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
}

int TwinMp::send(u32 type, const u8* data, int len, u64 timestamp) {
  if (!shm_ || len < 0) {
    return 0;
  }
  if (peer_gone()) {
    return len;
  }
  publish();
  // recv_replies promised nothing would come from this console before the reply window ends, and the other may
  // already have run past that point: whether it has depends on the machine, not the games. So a message sent
  // inside the window (the ACK that follows the replies) goes out as the window ends. The promise is a function
  // of the game alone, so both copies of the session see it the same.
  const u64 at = std::max(now_(), shm_->clock[me_].load(std::memory_order_relaxed));
  auto& r = shm_->ring[me_];
  const u64 tail = r.tail.load(std::memory_order_relaxed);
  while (tail - r.head.load(std::memory_order_acquire) >= kSlots) { // full: rare
    if (peer_gone()) {
      return len;
    }
    std::this_thread::yield();
  }
  Msg& m = r.slot[tail % kSlots];
  if (logging()) {
    std::fprintf(stderr, "[twin] %d send type %x len %d now %llu at %llu fc %02x%02x\n", me_, type, len,
                 static_cast<unsigned long long>(now_()), static_cast<unsigned long long>(at), len > 12 ? data[12] : 0,
                 len > 13 ? data[13] : 0);
  }
  m.at = at;
  m.timestamp = timestamp;
  m.type = type;
  m.len = static_cast<u32>(std::min<int>(len, kMaxLen));
  if (m.len) {
    std::memcpy(m.data, data, m.len);
  }
  r.tail.store(tail + 1, std::memory_order_release);
  jitter();
  return len;
}

const TwinMp::Msg* TwinMp::front(u64 by) {
  auto& r = shm_->ring[1 - me_];
  for (;;) {
    if (peer_gone_) {
      return nullptr;
    }
    const u64 head = r.head.load(std::memory_order_relaxed);
    if (head != r.tail.load(std::memory_order_acquire)) {
      const Msg& m = r.slot[head % kSlots];
      if (m.type == kDropped) {
        r.head.store(head + 1, std::memory_order_release);
        continue;
      }
      return m.at + kLead <= by ? &m : nullptr; // in order: a later one arrives later still
    }
    // Empty for now: final only once nothing sent before by - kLead can still come. The other writes a message
    // before it moves its clock past it, so once the clock is read the ring is read again: a message written
    // between the two reads must not pass for "nothing came".
    if (by < kLead) {
      return nullptr;
    }
    if (shm_->clock[1 - me_].load(std::memory_order_acquire) > by - kLead) {
      if (r.head.load(std::memory_order_relaxed) != r.tail.load(std::memory_order_acquire)) {
        continue;
      }
      return nullptr;
    }
    wait_for(by - kLead + 1);
    if (peer_gone_) {
      return nullptr;
    }
  }
}

void TwinMp::pop() {
  auto& r = shm_->ring[1 - me_];
  r.head.store(r.head.load(std::memory_order_relaxed) + 1, std::memory_order_release);
}

int TwinMp::take(const Msg* m, u8* data, u64* timestamp) {
  if (logging()) {
    std::fprintf(stderr, "[twin] %d take type %x len %u now %llu at %llu\n", me_, m->type, m->len,
                 static_cast<unsigned long long>(now_()), static_cast<unsigned long long>(m->at));
  }
  u32 len = std::min<u32>(m->len, 2048);
  if (len) {
    std::memcpy(data, m->data, len);
  }
  if (timestamp) {
    *timestamp = m->timestamp;
  }
  pop();
  return static_cast<int>(len);
}

// LanMp's rules, each answer as of game time now: a frame not regular at the front is dropped, then whatever
// is next is taken.
int TwinMp::recv_packet(u8* data, u64* timestamp) {
  if (!shm_) {
    return 0;
  }
  publish();
  const u64 now = now_();
  const Msg* m = front(now);
  if (m && m->type != 0) {
    pop();
    m = front(now);
  }
  return m ? take(m, data, timestamp) : 0;
}

int TwinMp::peek_host_packet(u8* data, u64* timestamp) {
  if (!shm_) {
    return 0;
  }
  publish();
  const Msg* m = front(now_());
  if (!m || m->type == 0) {
    return 0; // a regular frame is left for the client's own poll
  }
  return take(m, data, timestamp);
}

int TwinMp::recv_host_packet(u8* data, u64* timestamp) {
  if (!shm_) {
    return 0;
  }
  publish();
  const Msg* m = front(now_());
  return m ? take(m, data, timestamp) : 0;
}

int TwinMp::send_cmd(const u8* data, int len, u64 timestamp) {
  if (!shm_) {
    return 0;
  }
  publish();
  // Replies that have arrived by now are stale: drop them, as LanMp does, before they pass for this CMD's.
  const u64 now = now_();
  if (peer_gone()) {
    return len;
  }
  if (now >= kLead && shm_->clock[1 - me_].load(std::memory_order_acquire) <= now - kLead) {
    wait_for(now - kLead + 1);
  }
  auto& r = shm_->ring[1 - me_];
  const u64 tail = r.tail.load(std::memory_order_acquire);
  for (u64 i = r.head.load(std::memory_order_relaxed); i != tail; ++i) {
    Msg& m = r.slot[i % kSlots];
    if (m.at + kLead > now) {
      break;
    }
    if (m.type != kDropped && (m.type & 0xFFFF) == 2) {
      m.type = kDropped;
    }
  }
  return send(1, data, len, timestamp);
}

// Called as the CMD finishes going out. The replies come in the window that follows (on the hardware, within
// it); this console sends nothing until the window ends, so it promises that much, and the guest can run
// through the window to answer.
u16 TwinMp::recv_replies(u8* packets, u64 timestamp, u16 aidmask) {
  if (!shm_ || peer_gone()) {
    return 0;
  }
  publish();
  const u64 now = now_();
  // The last CMD this side sent says how long its window is: 112 us plus a slot per client.
  u64 window_us = 112 + 10 * 15;
  {
    auto& mine = shm_->ring[me_];
    const u64 tail = mine.tail.load(std::memory_order_relaxed);
    for (u64 i = tail; i-- > 0 && tail - i <= kSlots;) {
      const Msg& m = mine.slot[i % kSlots];
      if (m.type != 1) {
        continue;
      }
      if (m.len >= 12 + 28) {
        u16 clienttime, clientmask;
        std::memcpy(&clienttime, m.data + 12 + 24, 2);
        std::memcpy(&clientmask, m.data + 12 + 26, 2);
        window_us = 112 + (u64(clienttime) + 10) * static_cast<u64>(std::max(1, popcount16(clientmask & 0xFFFE)));
      }
      break;
    }
  }
  // The reply window as the hardware has it. The CMD takes kLead to reach the other console, which answers when
  // it sees it, and the answer takes kLead back: a reply to a CMD sent at s is sent at s + kLead + its own delay,
  // and counts as in time when that, less the lead it was held up by, falls inside the window. So replies are
  // judged as of `until + kLead`, and the window closes once the other's clock has passed that.
  const u64 until = now + static_cast<u64>(static_cast<double>(window_us) * kTicksPerUs);
  {
    const u64 cur = shm_->clock[me_].load(std::memory_order_relaxed);
    if (until > cur) {
      shm_->clock[me_].store(until, std::memory_order_release);
    }
  }
  u16 ret = 0;
  auto& r = shm_->ring[1 - me_];
  for (;;) {
    const u64 head = r.head.load(std::memory_order_relaxed);
    if (head == r.tail.load(std::memory_order_acquire)) {
      if (shm_->clock[1 - me_].load(std::memory_order_acquire) >= until + kLead) { // the window closed...
        if (head != r.tail.load(std::memory_order_acquire)) {
          continue; // ...unless a reply came meanwhile
        }
        if (logging()) {
          std::fprintf(stderr, "[twin] %d window closed now %llu until %llu got %x\n", me_,
                       static_cast<unsigned long long>(now), static_cast<unsigned long long>(until), ret);
        }
        return ret;
      }
      // Wait for a message or the other's clock past the window, whichever comes first.
      ++waits_;
      const auto t0 = std::chrono::steady_clock::now();
      auto next_check = t0 + std::chrono::milliseconds(20);
      Patience patience(*this, 1 - me_);
      bool left = false;
      for (unsigned spin = 0; r.head.load(std::memory_order_relaxed) == r.tail.load(std::memory_order_acquire) &&
                              shm_->clock[1 - me_].load(std::memory_order_acquire) < until + kLead;
           ++spin) {
        if (spin < 4000) {
          continue;
        }
        if (spin < 40000) {
          std::this_thread::yield();
        } else {
          ::usleep(500);
        }
        if (std::chrono::steady_clock::now() >= next_check) {
          next_check += std::chrono::milliseconds(20);
          if (peer_gone() || (alive_ && !alive_()) || patience.spent()) {
            mark_peer_gone();
            left = true;
            break;
          }
        }
      }
      wait_ns_ += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
      if (left) {
        return ret;
      }
      continue;
    }
    Msg& m = r.slot[head % kSlots];
    if (m.type == kDropped) {
      pop();
      continue;
    }
    const bool good = (m.type & 0xFFFF) == 2 && m.timestamp >= timestamp - 32;
    if (logging()) {
      std::fprintf(stderr, "[twin] %d window now %llu until %llu msg type %x at %llu ts %llu cmdts %llu %s\n", me_,
                   static_cast<unsigned long long>(now), static_cast<unsigned long long>(until), m.type,
                   static_cast<unsigned long long>(m.at), static_cast<unsigned long long>(m.timestamp),
                   static_cast<unsigned long long>(timestamp),
                   m.at >= until + kLead ? "LATE"
                   : good                ? "good"
                                         : "stale");
    }
    if (m.at >= until + kLead) {
      return ret; // sent after the window: not this CMD's
    }
    if (good) {
      const u32 aid = m.type >> 16;
      if (aid >= 1 && aid <= 15 && m.len) {
        std::memcpy(&packets[(aid - 1) * 1024], m.data, std::min<u32>(m.len, 1024));
        ret |= static_cast<u16>(1 << aid);
      }
      pop();
      return ret; // the one other console has answered
    }
    pop(); // anything else in the window is dropped, as LanMp does
    (void)aidmask;
  }
}

} // namespace ds::net
