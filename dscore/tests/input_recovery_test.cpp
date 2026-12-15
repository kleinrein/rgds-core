// SPDX-License-Identifier: GPL-3.0-or-later
// Simulate a whole lost burst and a sender stalled inside a radio read. No next frame can rescue either process.
#include "check.h"
#include "net/input_link.h"
#include "net/twin_mp.h"

#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace ds;

static input::Frame pad(u32 n) {
  input::Frame f{};
  f.buttons = static_cast<u16>(1u << (n % 10));
  f.x = static_cast<u8>(3 * n);
  f.y = static_cast<u8>(5 * n);
  f.down = n % 2;
  f.mic[7] = static_cast<s8>(-int(n));
  return f;
}

static void recover(u32 count) {
  char path[] = "/tmp/ds-retry-XXXXXX";
  int tmp = mkstemp(path);
  CHECK(tmp >= 0);
  close(tmp);
  net::TwinMp host(path, true, [] { return u64(CYCLES_PER_FRAME); });
  CHECK(host.ok());
  host.set_patience_ms(2000);

  // Discard every datagram. Even the first contact is lost, so the receiver can't ask yet.
  int sink = socket(AF_INET, SOCK_DGRAM, 0);
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  socklen_t len = sizeof addr;
  CHECK(sink >= 0 && bind(sink, reinterpret_cast<sockaddr*>(&addr), len) == 0);
  CHECK(getsockname(sink, reinterpret_cast<sockaddr*>(&addr), &len) == 0);
  const int port = ntohs(addr.sin_port);
  auto tx = net::InputLink::sender("127.0.0.1:" + std::to_string(port));
  CHECK(tx->ok());
  for (u32 n = 0; n < count; ++n) {
    tx->push(n, pad(n));
  }
  close(sink);

  const pid_t child = fork();
  CHECK(child >= 0);
  if (!child) {
    net::TwinMp guest(path, false, [] { return u64(CYCLES_PER_FRAME); });
    CHECK(guest.ok());
    unlink(path);
    auto rx = net::InputLink::receiver(port);
    CHECK(rx->ok());
    for (u32 n = 0; n < count; ++n) {
      input::Frame f;
      // For the longer burst, the first retry misses frame 0. The sender must also service the ask.
      CHECK(rx->get(n, f, 1000));
      CHECK(f == pad(n));
    }
    guest.publish();
    _exit(0);
  }
  int retries = 0;
  host.set_on_stall([&] {
    ++retries;
    tx->resend_recent();
  });
  u8 packet[2048];
  CHECK(host.recv_packet(packet, nullptr) == 0);
  int status;
  CHECK(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
  CHECK(!host.peer_gone() && retries >= (count > net::InputLink::kRepeat ? 2 : 1));
  std::printf("Recovered %u inputs in %.1f ms with %d retries\n", count, host.wait_ms(), retries);
}

int main() {
  unsetenv("DS_TWIN_LEAD_US");
  recover(1);
  recover(12);
}
