// SPDX-License-Identifier: GPL-3.0-or-later
// Files inside a DS cartridge image, read by path (the header's file tables) and out of its NARC archives. What the
// DS companion shows (names, types, icons) comes from the player's own game this way; RG DS ships none of it.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace play::ds {

using Bytes = std::vector<uint8_t>;

inline uint16_t u16(const uint8_t* p) {
    return uint16_t(p[0] | p[1] << 8);
}

inline uint32_t u32(const uint8_t* p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

class Cartridge {
public:
    // Reads `size` bytes at an offset of the image; false past its end.
    using Read = std::function<bool(uint32_t offset, uint8_t* to, uint32_t size)>;

    bool open(Read read);

    const std::string& code() const { return code_; } // "IPKE"

    // A file by its path ("a/0/0/2"); empty when there is none.
    Bytes file(const std::string& path) const;

private:
    Read read_;
    std::string code_;
    uint32_t fat_ = 0, fat_size_ = 0;
    Bytes names_;
};

// A NARC archive's members.
class Archive {
public:
    Archive() = default;
    explicit Archive(Bytes bytes);

    size_t size() const { return members_.size(); }

    struct View {
        const uint8_t* data = nullptr;
        size_t size = 0;
    };

    View operator[](size_t i) const {
        return i < members_.size() ? View{bytes_.data() + members_[i].first, members_[i].second} : View{};
    }

private:
    Bytes bytes_;
    std::vector<std::pair<uint32_t, uint32_t>> members_; // offset, size
};

} // namespace play::ds
