// SPDX-License-Identifier: GPL-3.0-or-later
#include "ds/cartridge.hpp"

#include <cstring>

namespace play::ds {

namespace {
constexpr uint32_t most = 64u << 20; // no table or archive here is near this; a damaged image is
}

bool Cartridge::open(Read read) {
    read_ = std::move(read);
    names_.clear();
    uint8_t head[0x60];
    if (!read_ || !read_(0, head, sizeof head)) {
        return false;
    }
    code_.assign(reinterpret_cast<const char*>(head + 0x0C), 4);
    const uint32_t names = u32(head + 0x40), names_size = u32(head + 0x44);
    fat_ = u32(head + 0x48);
    fat_size_ = u32(head + 0x4C);
    if (names_size < 8 || names_size > most || fat_size_ > most) {
        return false;
    }
    names_.resize(names_size);
    if (!read_(names, names_.data(), names_size)) {
        names_.clear();
        return false;
    }
    return true;
}

Bytes Cartridge::file(const std::string& path) const {
    uint32_t folder = 0; // the root; a folder's number without its 0xF000
    size_t from = 0;
    while (from <= path.size() && !names_.empty()) {
        const size_t slash = path.find('/', from);
        const std::string want = path.substr(from, slash == std::string::npos ? std::string::npos : slash - from);
        const size_t row = size_t(folder) * 8;
        if (row + 8 > names_.size()) {
            return {};
        }
        size_t at = u32(&names_[row]);
        uint32_t id = u16(&names_[row + 4]);
        bool stepped = false;
        while (at < names_.size() && names_[at]) {
            const bool is_folder = (names_[at] & 0x80) != 0;
            const size_t length = names_[at] & 0x7F, next = at + 1 + length + (is_folder ? 2 : 0);
            if (next > names_.size()) {
                return {};
            }
            if (length == want.size() && !std::memcmp(&names_[at + 1], want.data(), length)) {
                if (is_folder && slash != std::string::npos) {
                    folder = u16(&names_[at + 1 + length]) & 0x0FFF;
                    stepped = true;
                    break;
                }
                if (!is_folder && slash == std::string::npos) {
                    uint8_t span[8];
                    if ((id + 1) * 8 > fat_size_ || !read_(fat_ + id * 8, span, 8)) {
                        return {};
                    }
                    const uint32_t begin = u32(span), end = u32(span + 4);
                    if (end < begin || end - begin > most) {
                        return {};
                    }
                    Bytes out(end - begin);
                    return out.empty() || read_(begin, out.data(), end - begin) ? out : Bytes{};
                }
            }
            id += !is_folder;
            at = next;
        }
        if (!stepped) {
            return {};
        }
        from = slash + 1;
    }
    return {};
}

Archive::Archive(Bytes bytes) : bytes_(std::move(bytes)) {
    if (bytes_.size() < 0x1C || std::memcmp(bytes_.data(), "NARC", 4) != 0) {
        return;
    }
    // Three blocks: the members' spans, their names (unused) and the data the spans count from.
    const size_t table = u16(&bytes_[0x0C]);
    if (table + 12 > bytes_.size()) {
        return;
    }
    const size_t table_size = u32(&bytes_[table + 4]), count = u16(&bytes_[table + 8]);
    const size_t names = table + table_size;
    if (names + 8 > bytes_.size() || table + 12 + count * 8 > bytes_.size()) {
        return;
    }
    const size_t data = names + u32(&bytes_[names + 4]) + 8;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t* span = &bytes_[table + 12 + i * 8];
        const uint64_t begin = data + uint64_t(u32(span)), end = data + uint64_t(u32(span + 4));
        members_.emplace_back(begin <= end && end <= bytes_.size() ? std::pair(uint32_t(begin), uint32_t(end - begin))
                                                                   : std::pair(0u, 0u));
    }
}

} // namespace play::ds
