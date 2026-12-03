#pragma once
// The Control Center's state, without SDL (tests/control_center_test.cpp). A shade pulled down from the top edge of
// either screen, as on a phone: it follows the finger, opens or springs back when let go, and holds quick toggles,
// sliders and the music that is playing. The drawing and the launcher's side are control_center_screen.hpp.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <string>
#include <utility>
#include "launcher/kinetics.hpp"

namespace cc {

// How far down the shade is: 0 out of sight above the panel, 1 all the way down.
struct Shade {
    double shown = 0, velocity = 0; // velocity in shown-units a millisecond
    double target = 0;
    bool held = false, settling = false;
    // A little under critical damping: the shade lands with a hint of give, a closing one leaves without a bounce.
    static constexpr double zeta = .82, omega = .022; // rad/ms

    // Past the bottom the shade gets heavy: a few pixels of give, no more.
    static double rubber(double f) { return f <= 1 ? std::max(0.0, f) : 1 + (1 - std::exp(-(f - 1) * 3)) * .03; }

    // Opening on release, like the Home swipe: far enough down and not heading back up, or thrown down.
    static constexpr double reach = .30, flick = .45, cancel = -.25; // fraction of the panel; px/ms

    static bool opens(double fraction, double speed) {
        return (fraction >= reach && speed > cancel) || (fraction >= .04 && speed >= flick);
    }

    // Pushing an open shade back up: past a third, or thrown up.
    static bool closes(double fraction, double speed) {
        return (fraction <= 1 - reach && speed < -cancel) || (fraction <= .96 && speed <= -flick);
    }

    void hold(double fraction) {
        held = true;
        settling = false;
        shown = rubber(fraction);
        velocity = 0;
    }

    // speed in px/ms along the pull (positive down), over a panel `height` px tall
    void release(bool open, double speed, double height) {
        held = false;
        target = open ? 1 : 0;
        velocity = std::clamp(speed / height, -.02, .02);
        settling = true;
    }

    void open() {
        target = 1;
        settling = !held;
    }

    void close() {
        held = false;
        target = 0;
        settling = true;
    }

    void snap(bool open) {
        held = settling = false;
        shown = target = open ? 1 : 0;
        velocity = 0;
    }

    // Advances the spring; true while it still moves.
    bool step(double dt) {
        if (held || !settling) {
            return held;
        }
        dt = std::clamp(dt, 0.0, 50.0);
        // Semi-implicit Euler in 4 ms steps: stable at any frame rate.
        while (dt > 0) {
            const double h = std::min(dt, 4.0);
            const double force = -omega * omega * (shown - target) - 2 * zeta * omega * velocity;
            velocity += force * h;
            shown += velocity * h;
            dt -= h;
        }
        // A closing shade never swings through the top edge and back into sight.
        if (target == 0 && shown < 0) {
            shown = velocity = 0;
        }
        if (std::abs(shown - target) < .001 && std::abs(velocity) < .00005) {
            shown = target;
            velocity = 0;
            settling = false;
        }
        return settling;
    }

    bool visible() const { return held || settling || shown > .0005; }

    bool moving() const { return held || settling; }

    bool down() const { return !held && !settling && shown >= .999; }

    // Where the panel's content sits: shown clamped to the panel, so a landing's give never opens a gap at the top.
    double position() const { return std::clamp(shown, 0.0, 1.0); }
};

// The shade's controls, for the D-pad. Rows of items over twelve columns (three wide tiles over a grid of six
// symbols a row); an item spans the columns it covers.
enum Item : int {
    Wifi,
    Bluetooth,
    Beam,  // games to another RG DS nearby (beam_screen.hpp)
    Tile0, // ten toggles: Mute, Theme, Power mode, Airplane mode, File sharing, USB, Vibration, Sounds, Nearby,
           // Screenshot (control_center_screen.hpp's CcTile, in that order)
    TileLast = Tile0 + 9,
    Brightness,
    Volume,
    Music,
    Settings,
    Power,
    Count
};

constexpr int tiles = 10;

// The symbol grid, two rows of six, as the eye scans it: what is switched most first. Settings and Power close it.
constexpr std::array<int, 12> grid = {Tile0 + 0, Tile0 + 1, Tile0 + 2, Tile0 + 3, Tile0 + 6, Tile0 + 7,
                                      Tile0 + 4, Tile0 + 5, Tile0 + 8, Tile0 + 9, Settings,  Power};

inline int grid_slot(int item) {
    for (size_t i = 0; i < grid.size(); i++) {
        if (grid[i] == item) {
            return int(i);
        }
    }
    return -1;
}

struct Span {
    int row, from, to; // columns [from, to)
};

inline Span span(int item) {
    if (item == Wifi) {
        return {0, 0, 4};
    }
    if (item == Bluetooth) {
        return {0, 4, 8};
    }
    if (item == Beam) {
        return {0, 8, 12};
    }
    if (const int slot = grid_slot(item); slot >= 0) {
        return {1 + slot / 6, slot % 6 * 2, slot % 6 * 2 + 2};
    }
    if (item == Brightness) {
        return {3, 0, 12};
    }
    if (item == Volume) {
        return {4, 0, 12};
    }
    return {5, 0, 12}; // Music
}

constexpr int rows = 6;

// The D-pad over the grid. `column` is the column the player last moved to, so going down through a wide slider
// and back up lands where they came from. Left/Right on a slider or the music row is the caller's (it adjusts).
struct Focus {
    int item = Wifi, column = 0;

    void to(int next) {
        item = std::clamp(next, 0, int(Count) - 1);
        const Span s = span(item);
        if (column < s.from || column >= s.to) {
            column = s.from;
        }
    }

    // dx -1/1 or dy -1/1; true when the focus moved.
    bool move(int dx, int dy) {
        const Span here = span(item);
        if (dx) {
            for (int i = 0; i < Count; i++) {
                const Span s = span(i);
                if (s.row == here.row && (dx > 0 ? s.from == here.to : s.to == here.from)) {
                    item = i;
                    column = dx > 0 ? s.from : s.to - 1;
                    return true;
                }
            }
            return false;
        }
        const int row = here.row + dy;
        if (row < 0 || row >= rows) {
            return false;
        }
        for (int i = 0; i < Count; i++) {
            const Span s = span(i);
            if (s.row == row && column >= s.from && column < s.to) {
                item = i;
                return true;
            }
        }
        return false;
    }
};

// The small sheets that open over the shade, all inside it: nothing takes the player to another page.
// About: a small card naming a control, what it is doing and what it does, from a long press or X.
enum class Sheet {
    None,
    Wifi,
    Bluetooth,
    PowerMode,
    Sharing,
    PowerMenu,
    Beam,
    About,
    Nearby
};

// A press that is pending a second one (Restart, Power off): armed for a few seconds.
struct Arm {
    int row = -1;
    uint32_t at = 0;
    static constexpr uint32_t window = 4000;

    bool armed(int which, uint32_t now) const { return row == which && now - at < window; }

    // True on the second press inside the window; the first arms it.
    bool press(int which, uint32_t now) {
        if (armed(which, now)) {
            row = -1;
            return true;
        }
        row = which;
        at = now;
        return false;
    }
};

// A colour change on a tile (lit or not) takes 160 ms instead of snapping.
struct Lit {
    bool value = false;
    float from = 0;
    uint32_t at = 0;
    bool seen = false;

    float at_time(uint32_t now, bool animated) const {
        float t = animated ? std::min(1.f, float(now - at) / 160.f) : 1.f;
        t = 1 - (1 - t) * (1 - t) * (1 - t);
        return from + (float(value) - from) * t;
    }

    // Takes the new value; true when a slide began.
    bool set(bool lit, uint32_t now, bool animated) {
        if (!seen) {
            seen = true;
            value = lit;
            from = float(lit);
            at = now - 1000;
            return false;
        }
        if (lit == value) {
            return false;
        }
        from = at_time(now, animated);
        value = lit;
        at = now;
        return true;
    }
};

// Everything the launcher keeps for the shade between frames.
struct Ui {
    Shade shade;
    Focus focus;
    Sheet sheet = Sheet::None;
    int sheet_focus = 0, sheet_scroll = 0;
    uint32_t sheet_at = 0, sheet_closed_at = 0;
    Sheet closing = Sheet::None; // the sheet still sliding away
    bool keys = false;           // the focus ring shows: a key was pressed since the last touch
    // The touch in hand. Candidate: a press in the top strip that is not yet a pull (a tap there still goes to the
    // page). Pull: the shade follows the finger. Press: on a control, acted on at the lift. Slider: a slider
    // follows the finger. Scroll: a sheet's list follows it. Rail: it holds the list's scrollbar. Outside: off a sheet, which closes it. Swallow: the
    // rest of a touch that already did its thing.
    enum class Touch {
        None,
        Candidate,
        Pull,
        Press,
        Slider,
        Scroll,
        Rail,
        Outside,
        Swallow
    };
    static constexpr uint32_t long_press = 450; // a press held this long shows what the control is and its choices
    Touch touch = Touch::None;
    bool from_top = false; // the pull began on the upper screen
    bool was_down = false; // the pull began with the shade down (pushing it back up)
    bool passing = false;  // replaying a top-strip tap to the page underneath
    int down_x = 0, down_y = 0, press = -1, part = 0, scroll_from = 0, rail_grab = 0, slider = -1;
    uint32_t pressed_at = 0; // when the press in hand began (its long press)
    int about = -1;          // the item the About card describes (Sheet::About)
    rgds::FingerSpeed finger;
    Arm arm;
    std::array<Lit, Count + 4> lit{}; // tiles, then the sheets' switches
    // Device requests waiting for the one helper: airplane mode turns two radios off, a sheet's switch then scans.
    std::deque<std::pair<std::string, std::string>> ops;
    std::string op;                                  // the request this shade started, while it runs
    bool airplane_wifi = false, airplane_bt = false; // what airplane mode turned off, to turn back on
    int music_part = 2;                              // the music row's buttons: 0 the card, 1 back, 2 play, 3 next
    uint32_t ticked = 0;
    // A password for a new network goes through the launcher's keyboard; afterwards the shade comes back.
    int edit_page = -1, edit_focus = 0;
};

} // namespace cc
