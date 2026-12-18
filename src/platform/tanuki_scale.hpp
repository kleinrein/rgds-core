#pragma once

#include <algorithm>
#include <array>
#include <string>

namespace tanuki {
inline constexpr std::array<const char*, 9> scales = {"1", "1.25", "1.5", "1.75", "2", "2.25", "2.5", "2.75", "3"};

inline bool valid_scale(const std::string& value) {
    return std::find(scales.begin(), scales.end(), value) != scales.end();
}
} // namespace tanuki
