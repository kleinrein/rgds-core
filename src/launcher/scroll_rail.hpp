#pragma once
#include <algorithm>
#include <cmath>

namespace rgds {
// A vertical scrollbar (App::draw_scrollbar): what it draws and what a finger on it does, from the same numbers.
struct ScrollRail {
    int top = 0, height = 0, thumb = 0, maximum = 0; // maximum: the list's scroll range, 0 when it all fits

    static ScrollRail of(int top, int height, int view, int maximum, int smallest = 40) {
        ScrollRail rail;
        rail.top = top;
        rail.height = height;
        rail.maximum = std::max(0, maximum);
        rail.thumb =
            std::min(height, std::max(smallest, int(double(height) * view / std::max(1, view + rail.maximum))));
        return rail;
    }

    bool shown() const { return maximum > 0; }

    bool hit(int y) const { return shown() && y >= top && y < top + height; }

    int offset(int scroll) const {
        return shown() ? int(std::clamp(scroll, 0, maximum) * double(height - thumb) / maximum) : 0;
    }

    // Where a finger holds the thumb: where it lands, or the middle when it lands beside it.
    int grab(int y, int scroll) const {
        const int at = y - top - offset(scroll);
        return at >= 0 && at < thumb ? at : thumb / 2;
    }

    int seek(int y, int held) const {
        return std::clamp(int(std::lround(double(y - top - held) * maximum / std::max(1, height - thumb))), 0, maximum);
    }
};
}
