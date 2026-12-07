// SPDX-License-Identifier: GPL-3.0-or-later
// Two handhelds that both started hosting a two-console session: the one whose address on the shared network is
// higher joins the other. Every RG DS also has the USB network's 10.55.0.1, which must not decide it.
#include "check.h"
#include "net/lan_mp.h"

using ds::net::LanMp;

static ds::u32 ip(int a, int b, int c, int d) {
  return static_cast<ds::u32>(a) << 24 | static_cast<ds::u32>(b) << 16 | static_cast<ds::u32>(c) << 8 |
         static_cast<ds::u32>(d);
}

int main() {
  const ds::u32 mask24 = ip(255, 255, 255, 0);
  // RG DS at .115, Plus at .111, both with usb0 10.55.0.1/24
  const std::vector<std::pair<ds::u32, ds::u32>> rgds = {{ip(10, 55, 0, 1), mask24}, {ip(192, 168, 68, 115), mask24}};
  const std::vector<std::pair<ds::u32, ds::u32>> plus = {{ip(10, 55, 0, 1), mask24}, {ip(192, 168, 68, 111), mask24}};
  CHECK(LanMp::rival_wins(ip(192, 168, 68, 111), rgds));  // the RG DS gives way
  CHECK(!LanMp::rival_wins(ip(192, 168, 68, 115), plus)); // the Plus keeps hosting
  // no shared network known: the lowest address of ours, as before
  CHECK(LanMp::rival_wins(ip(10, 0, 0, 2), {{ip(10, 0, 0, 9), 0}}));
  CHECK(!LanMp::rival_wins(ip(10, 0, 0, 9), {{ip(10, 0, 0, 2), 0}}));
  return 0;
}
