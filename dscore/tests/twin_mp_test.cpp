// SPDX-License-Identifier: GPL-3.0-or-later
// Two processes like the game and its headless child. Only the trigger travels through the pipe.
// The clock, packets and departure must be seen through the shared block.
#include "check.h"
#include "net/twin_mp.h"

#include <sys/wait.h>
#include <unistd.h>

using namespace ds;
using net::TwinMp;

int main() {
  unsetenv("DS_TWIN_LEAD_US");
  char path[] = "/tmp/ds-twin-XXXXXX";
  const int fd = mkstemp(path);
  CHECK(fd >= 0);
  close(fd);
  u64 now = 0;
  TwinMp host(path, true, [&] { return now; });
  CHECK(host.ok());
  int trigger[2];
  CHECK(pipe(trigger) == 0);
  constexpr int rounds = 1024; // wrap the ring twice
  const pid_t child = fork();
  CHECK(child >= 0);
  if (!child) {
    close(trigger[1]);
    TwinMp guest(path, false, [&] { return now; });
    CHECK(guest.ok());
    unlink(path);
    auto next = [&] {
      u8 go;
      CHECK(read(trigger[0], &go, 1) == 1);
    };
    for (int i = 1; i <= rounds; ++i) {
      next();
      if (i % 64 == 0) {
        usleep(2000); // long enough for the host to park
      }
      now = i * u64(CYCLES_PER_FRAME);
      guest.publish();
      next();
      if (i % 64 == 0) {
        usleep(2000);
      }
      // No clock change. The reply itself must release the host.
      const u8 byte = static_cast<u8>(i);
      CHECK(guest.send_reply(&byte, 1, now, 1) == 1);
    }
    next();
    now += CYCLES_PER_FRAME;
    guest.publish(); // close an empty reply window
    next();
    usleep(2000);
    guest.leave();
    _exit(0);
  }

  close(trigger[0]);
  auto go = [&] {
    CHECK(write(trigger[1], "x", 1) == 1);
  };
  host.set_patience_ms(1000);
  u8 packets[15 * 1024] = {};
  for (int i = 1; i <= rounds; ++i) {
    const u64 frame = i * u64(CYCLES_PER_FRAME);
    now = frame + TwinMp::kDefaultLead - 1;
    go();
    CHECK(host.recv_packet(packets, nullptr) == 0);
    go();
    CHECK(host.recv_replies(packets, frame, 2) == 2);
    CHECK(packets[0] == static_cast<u8>(i));
  }
  go();
  CHECK(host.recv_replies(packets, now, 2) == 0);
  CHECK(!host.peer_gone());
  now += 2 * CYCLES_PER_FRAME;
  go();
  CHECK(host.recv_packet(packets, nullptr) == 0);
  close(trigger[1]);
  int status;
  CHECK(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
  CHECK(host.peer_gone());

  // A process killed without leave() has no one to signal the sleeper.
  char stalled[] = "/tmp/ds-stalled-XXXXXX";
  const int tmp = mkstemp(stalled);
  CHECK(tmp >= 0);
  close(tmp);
  TwinMp alone(stalled, true, [&] { return now; });
  unlink(stalled);
  CHECK(alone.ok());
  alone.set_peer_alive([] { return false; });
  CHECK(alone.recv_replies(packets, now, 2) == 0);
  CHECK(alone.peer_gone());
  return 0;
}
