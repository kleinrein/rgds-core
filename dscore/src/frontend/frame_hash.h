// SPDX-License-Identifier: GPL-3.0-or-later
// DSperate - Nintendo DS emulator. Copyright (C) 2026 DSperate contributors.
// DS_FRAME_HASH: one line a frame with a hash of what two copies of a console must agree on (main RAM, the WRAMs,
// DTCM) and both CPUs' registers. Shared by the SDL and headless frontends so a pair can be compared line by line.
// DS_FRAME_HASH=2 also hashes the pieces (main RAM in 64 KB blocks, firmware, BIOS) to find where two boots differ.
#pragma once
#include "core/cpu/timing_mode.h"
#include "core/nds.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ds::frontend {

inline u64 fnv64(const u8* p, size_t n, u64 h = 1469598103934665603ull) {
  for (size_t k = 0; k < n; ++k) {
    h = (h ^ p[k]) * 1099511628211ull;
  }
  return h;
}

inline bool frame_hash_on() {
  static const bool on = std::getenv("DS_FRAME_HASH") != nullptr;
  return on;
}

// What a two-console session needs both programs to agree on, once, just before the first frame. A run whose
// "[boot]" lines differ (engine's stderr against the hidden console's log) did not start the same machine.
inline void boot_line(NDS& nds, const char* who) {
  std::fprintf(stderr, "[boot] %s bios %016llx firmware %016llx (%zu bytes) slot2 %s timing %s save %016llx\n", who,
               static_cast<unsigned long long>(nds.bios_id),
               static_cast<unsigned long long>(fnv64(nds.firmware.data(), nds.firmware.size())), nds.firmware.size(),
               nds.slot2 ? "present" : "none", timing_name(),
               static_cast<unsigned long long>(nds.cart ? fnv64(nds.cart->sram().data(), nds.cart->sram().size()) : 0));
}

inline void frame_hash_print(NDS& nds, long frame) {
  u64 h = fnv64(nds.bus.main_ram.get(), 4u << 20);
  h = fnv64(nds.bus.shared_wram.get(), 32u << 10, h);
  h = fnv64(nds.bus.arm7_wram.get(), 64u << 10, h);
  h = fnv64(nds.bus.dtcm.get(), 16u << 10, h);
  const auto& a9 = nds.cpu(Cpu::ARM9).hot;
  const auto& a7 = nds.cpu(Cpu::ARM7).hot;
  std::fprintf(stderr, "[fh] %ld mem %016llx a9", frame, static_cast<unsigned long long>(h));
  for (int r = 0; r < 16; ++r) {
    std::fprintf(stderr, " %08x", a9.regs[r]);
  }
  std::fprintf(stderr, " %08x a7", a9.cpsr);
  for (int r = 0; r < 16; ++r) {
    std::fprintf(stderr, " %08x", a7.regs[r]);
  }
  std::fprintf(stderr, " %08x\n", a7.cpsr);
  static const char* detail = std::getenv("DS_FRAME_HASH");
  if (detail && std::strcmp(detail, "2") == 0) {
    std::fprintf(stderr, "[fr] %ld bios %016llx fw %016llx fwsize %zu", frame,
                 static_cast<unsigned long long>(nds.bios_id), static_cast<unsigned long long>(nds.firmware_id),
                 nds.firmware.size());
    std::fprintf(stderr, " fwhash %016llx",
                 static_cast<unsigned long long>(fnv64(nds.firmware.data(), nds.firmware.size())));
    std::fprintf(stderr, " wram7 %016llx swram %016llx dtcm %016llx\n",
                 static_cast<unsigned long long>(fnv64(nds.bus.arm7_wram.get(), 64u << 10)),
                 static_cast<unsigned long long>(fnv64(nds.bus.shared_wram.get(), 32u << 10)),
                 static_cast<unsigned long long>(fnv64(nds.bus.dtcm.get(), 16u << 10)));
    for (u32 b = 0; b < (4u << 20); b += 64u << 10) {
      std::fprintf(stderr, "[fr] %ld ram %06x %016llx\n", frame, b,
                   static_cast<unsigned long long>(fnv64(nds.bus.main_ram.get() + b, 64u << 10)));
    }
  }
  static const char* dumpf = std::getenv("DS_FRAME_DUMP"); // "<frame>:<path>": main RAM + WRAM + DTCM after that frame
  if (dumpf && std::strchr(dumpf, ':') && std::atol(dumpf) == frame) {
    if (FILE* f = std::fopen(std::strchr(dumpf, ':') + 1, "wb")) {
      std::fwrite(nds.bus.main_ram.get(), 1, nds.bus.main_ram_size(), f);
      std::fwrite(nds.bus.shared_wram.get(), 1, 32u << 10, f);
      std::fwrite(nds.bus.arm7_wram.get(), 1, 64u << 10, f);
      std::fwrite(nds.bus.dtcm.get(), 1, 16u << 10, f);
      std::fclose(f);
    }
  }
}

} // namespace ds::frontend
