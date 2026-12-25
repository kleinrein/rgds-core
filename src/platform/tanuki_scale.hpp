#pragma once

#include <algorithm>
#include <array>
#include <string>

namespace tanuki {
inline constexpr std::array<const char*, 9> scales = {"1", "1.25", "1.5", "1.75", "2", "2.25", "2.5", "2.75", "3"};
// What a game without a choice of its own uses: one of the above, or "auto".
inline constexpr const char* default_scale = "auto";

inline bool valid_scale(const std::string& value) {
    return std::find(scales.begin(), scales.end(), value) != scales.end();
}

// What play.ini may hold and the menus may ask for: a scale, or "auto" (the engine picks it while it runs). Not in
// scales: the picker lists those, and the engine starts with a number.
inline bool valid_choice(const std::string& value) {
    return value == "auto" || valid_scale(value);
}
} // namespace tanuki
