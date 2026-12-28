// SPDX-License-Identifier: GPL-3.0-or-later
// Homebrew by its cartridge header. Homebrew draws with the CPU into the framebuffer (libdragon's text and sprites,
// sblobber64's whole menu), which GLideN64 shows only with framebuffer emulation; the player leaves that off for
// Nintendo's own library, which never needs it to be seen and runs faster without.
#pragma once

#include <cstddef>
#include <cstdint>

namespace play {

// The header's cartridge code (3B: the medium, N for a cartridge; 3C-3D: the game's two letters) is empty in what
// libdragon's older tool writes, and "ED" where homebrew names its save type for a flash cartridge. The bytes may be
// in any of the three dump orders, told by the first one: 80 as the cartridge has it, 37 halfword-swapped, 40
// word-swapped.
inline bool n64_homebrew(const uint8_t* header, size_t size) {
    if (size < 0x40) {
        return false;
    }
    const size_t flip = header[0] == 0x80 ? 0 : header[0] == 0x37 ? 1 : header[0] == 0x40 ? 3 : 4;
    if (flip == 4) {
        return false;
    }
    auto at = [&](size_t i) {
        return header[i ^ flip];
    };
    return at(0x3B) == 0 || (at(0x3C) == 'E' && at(0x3D) == 'D');
}

} // namespace play
