#pragma once
#include "launcher/model.hpp"
#include <array>
#include <fstream>

namespace rgds {
// Map brightness to five colour stops. Keep part of the original colour so illustrated
// objects remain distinct even where they have the same brightness.
struct WorldGrade {
    int strength = 0;
    std::array<unsigned, 5> stops{};

    bool operator==(const WorldGrade& other) const {
        return strength == other.strength && stops == other.stops;
    }

    static WorldGrade load(const fs::path& file) {
        WorldGrade grade;
        if (!fs::exists(file)) {
            return grade;
        }
        if (!fs::is_regular_file(file) || fs::file_size(file) > 128) {
            throw std::runtime_error("Invalid artwork grade");
        }
        std::ifstream in(file);
        if (!(in >> grade.strength) || grade.strength < 1 || grade.strength > 100) {
            throw std::runtime_error("Invalid artwork strength");
        }
        std::string rgb;
        for (auto& stop : grade.stops) {
            if (!(in >> rgb) || rgb.size() != 6 || rgb.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) {
                throw std::runtime_error("Invalid artwork colour");
            }
            stop = unsigned(std::stoul(rgb, nullptr, 16));
        }
        if (in >> rgb) {
            throw std::runtime_error("Unexpected artwork colour");
        }
        return grade;
    }

    void apply(unsigned char* pixels, int width, int height, int pitch) const {
        int ramp[256][3];
        for (int i = 0; i < 256; ++i) {
            const int k = i / 64, t = i * 4 - k * 255;
            for (int c = 0; c < 3; ++c) {
                const int shift = 16 - c * 8;
                const int a = (stops[k] >> shift) & 255, b = (stops[k + 1] >> shift) & 255;
                ramp[i][c] = (a * (255 - t) + b * t + 127) / 255 * strength;
            }
        }
        for (int y = 0; y < height; ++y) {
            auto* p = pixels + y * pitch;
            for (int x = 0; x < width; ++x, p += 4) {
                const auto& tone = ramp[(54 * p[0] + 183 * p[1] + 19 * p[2]) >> 8];
                for (int c = 0; c < 3; ++c) {
                    p[c] = static_cast<unsigned char>((tone[c] + (100 - strength) * p[c] + 50) / 100);
                }
            }
        }
    }
};
}
