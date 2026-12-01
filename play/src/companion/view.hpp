// SPDX-License-Identifier: GPL-3.0-or-later
// A second screen the player draws itself from what the game keeps in memory
// (and on its cartridge), for games whose own screens have nothing to show
// there: an explored-area map for Metroid II, a monster party, a farm diary.
// A profile's [view] names the format and the addresses it reads.
#pragma once
#include "companion/profile.hpp"
#include "companion/touch.hpp"
#include "ui/canvas.hpp"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace play {

class Core;
struct Look;

// The game's HUD as the split draws it this frame (Game Boy Advance), for a
// view that lays its pieces out itself: px is null while there is none.
// `key` is the see-through colour; `tint` gives a pixel the top screen's Colour.
struct HudPicture {
    const uint32_t* px = nullptr;
    int w = 0, h = 0;
    uint32_t key = 0;
    std::function<uint32_t(uint32_t)> tint;
};

// A light the frontend draws over the second screen where a finger is or was (the touch pad's finger, its trail, a
// tap's ripple), in the screen's 640x480 layout units: drawn on the panel each frame, so following a finger never
// redraws the canvas. Glow is a soft disc in the accent colour, Ring a thin circle in the ink colour.
struct TouchMark {
    enum Kind {
        Glow,
        Ring
    } kind = Glow;

    float x = 0, y = 0, radius = 0, alpha = 0;
};

class View {
public:
    virtual ~View() = default;

    // The lights to draw over the view now (TouchMark), added to `out`.
    virtual void touch_marks(std::vector<TouchMark>& out) const { (void)out; }

    // How many of the game's pixels the touch pad's mouse moves for a pixel of the screen the game is shown on, so a
    // slow slide moves the pointer as far on the top screen as the finger went on the pad (Flash; 1 elsewhere).
    virtual void set_pointer_scale(double x, double y) { (void)x, (void)y; }

    // Just before every live frame: input the game reads in that frame (the touch pad's motion, so it reaches the
    // game the frame the finger moved, not the next).
    virtual void before_frame(Core& live) { (void)live; }

    // After every live frame.
    virtual void update(Core& live, uint64_t frame) = 0;
    // Something to show (in play, with what the view needs read).
    virtual bool shown() const = 0;
    // Changes whenever draw() would draw something different.
    virtual uint64_t key(uint64_t frame) const = 0;
    virtual void draw(Canvas& out, const Look& look, const Font& font, uint64_t frame) const = 0;

    // A touch on the view; true when what draw() shows changed (a page chosen).
    virtual bool touch(const Touch& t) {
        (void)t;
        return false;
    }

    // Every finger on the second screen now, for a view that takes more than the one touch() follows (the touch pad:
    // a finger sliding while another holds the button). True when what draw() shows changed.
    virtual bool wants_fingers() const { return false; }

    virtual bool fingers(const std::vector<std::pair<int, int>>& down) {
        (void)down;
        return false;
    }

    // Once true when the view wants a tick from the motor (the touch pad's button taken by a press).
    virtual bool take_click() { return false; }

    // Shown in place of a [hud] strip's band, not above it (a board of the same numbers).
    virtual bool covers_hud() const { return false; }

    // The boxes of a HUD split this view shows itself. While it covers the
    // HUD, whatever else the HUD layer draws (dialogue, a boss's bar, a
    // message) goes back onto the game screen.
    virtual std::vector<Rect> hud_claims() const { return {}; }

    // What the view has learnt that the game itself doesn't keep (the explored
    // map), kept next to the save. Formats without any ignore these.
    virtual bool dirty() const { return false; }

    virtual bool save(std::string& bytes) const {
        (void)bytes;
        return false;
    }

    virtual void load(const std::string& bytes) { (void)bytes; }

    // Where the HUD is, set once by the companion.
    void set_hud(const HudPicture* hud) { hud_ = hud; }

protected:
    const HudPicture* hud_ = nullptr;
};

// The view for a profile's [view], or null for a format this build doesn't
// know or addresses that don't parse (`error` says which).
std::unique_ptr<View> make_view(const ViewSpec& spec, std::string& error);
// The system's own keyboard, for the home computers; null for a system without one.
std::unique_ptr<View> make_keyboard(const std::string& system);
// The system's own controller on the touch screen (companion/keypad.cpp): the ColecoVision's, the Intellivision's and
// the Atari 5200's keypad, the Sega Pico's storyware and pad under its pen, the Atari 2600's and 7800's switches, the
// Dreamcast's VMU screen; null for a system without one.
std::unique_ptr<View> make_controller(const std::string& system);

} // namespace play
