// SPDX-License-Identifier: GPL-3.0-or-later
// Hardware test for RG DS Core: for testers and support. The bottom panel is where you press, touch, speak and tap;
// the top panel shows what the handheld reported. Seven pages, switched with L/R or the tabs along the bottom:
//
//   Buttons   the controls drawn lighting up, the stick's reach and roundness, a log; below, a checklist to finish
//   Touch     draw below, the same strokes at full size above with a coverage map, the touch rate and jitter
//   Screens   solid colours, ramps and checkerboards on either panel or both, and a sync sweep across the hinge
//   Sound     left/right speaker tones and a sweep; the microphone's level, waveform, a recording played back
//   Rumble    every haptic pattern at four strengths and held rumble, its timeline drawn above
//   Battery   /sys/class/power_supply live with a chart, and the lid switch when the system shares it
//   Report    what passed, saved to $RGDS_APP_DATA/report.txt with the device model and date
//
//   hwtest [--page N]   (and the kit's --frames/--press/--tap/--shot for tests)
#include "sdl_extra.hpp"
#include "sysinfo.hpp"

#include "platform/haptics.hpp"
#include "rgds/appkit.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace kit = rgds::appkit;
using kit::Box;
using kit::Button;
using kit::Canvas;
using kit::Rgb;
using kit::Screen;

namespace {

constexpr const char* version = "1.0.2";

enum Page {
    Buttons,
    Touch,
    Screens,
    Sound,
    Rumble,
    Battery,
    Report,
    page_count
};

const char* tab_names[page_count] = {"Buttons", "Touch", "Screens", "Sound", "Rumble", "Battery", "Report"};
const char* page_titles[page_count] = {"Buttons & stick", "Touch",         "Screens", "Sound & microphone",
                                       "Rumble",          "Battery & lid", "Report"};

const Rgb good{38, 166, 91}, warn{230, 145, 20}, bad{214, 58, 58};

Box tab_track() {
    return {16, 10, 608, 44};
}

Box tab_box(int i) {
    const Box t = tab_track();
    const int x0 = t.x + t.w * i / page_count, x1 = t.x + t.w * (i + 1) / page_count;
    return {x0, t.y, x1 - x0, t.h};
}

std::string fixed(double v, int decimals) {
    char b[64];
    std::snprintf(b, sizeof(b), "%.*f", decimals, v);
    return b;
}

std::string percent(double fraction) {
    return std::to_string(int(std::lround(fraction * 100))) + "%";
}

// A translated template with {0}, {1}... filled in.
std::string fill(std::string s, const std::vector<std::string>& with) {
    for (size_t i = 0; i < with.size(); i++) {
        const std::string key = "{" + std::to_string(i) + "}";
        for (size_t at = s.find(key); at != std::string::npos; at = s.find(key, at + with[i].size())) {
            s.replace(at, key.size(), with[i]);
        }
    }
    return s;
}

// "3 of 16", translated.
std::string n_of(int n, int of) {
    return fill(kit::tr("{0} of {1}"), {std::to_string(n), std::to_string(of)});
}

// `s` in at most two lines of `width`, broken at a space (or between characters where there is none: Japanese, Chinese);
// what is still too long ends in dots.
std::vector<std::string> two_lines(const kit::Font& font, const std::string& s, int size, int width) {
    if (font.measure(s, size) <= width) {
        return {s};
    }
    size_t space = 0, any = 0;
    for (size_t at = 1; at < s.size(); at++) {
        if ((s[at] & 0xC0) == 0x80) {
            continue; // inside a character
        }
        if (font.measure(s.substr(0, at), size) > width) {
            break;
        }
        any = at;
        if (s[at] == ' ') {
            space = at;
        }
    }
    const size_t cut = space ? space : any;
    if (!cut) {
        return {font.fit(s, size, width)};
    }
    return {s.substr(0, cut), font.fit(s.substr(space ? cut + 1 : cut), size, width)};
}

// The same, centred on (cx, cy).
void centred_lines(Canvas& c, const kit::Font& font, int cx, int cy, const std::string& s, int size, int width,
                   Rgb ink) {
    const auto lines = two_lines(font, s, size, width);
    const int step = size + 4;
    int y = cy - step * int(lines.size() - 1) / 2;
    for (const auto& line : lines) {
        kit::text(c, font, cx, font.centred(size, y), line, size, ink, 0);
        y += step;
    }
}

// ---- Buttons ----------------------------------------------------------------------------------------------------

// The saved checklist keeps these numbers: R3 and the right stick (2026-12-01) came after the stick.
enum Item {
    iA,
    iB,
    iX,
    iY,
    iUp,
    iDown,
    iLeft,
    iRight,
    iL,
    iR,
    iL2,
    iR2,
    iStart,
    iSelect,
    iL3,
    iStick,
    iR3,
    iRStick,
    item_count
};

const char* item_names[item_count] = {"A", "B",  "X",  "Y",     "Up",     "Down", "Left",  "Right", "L",
                                      "R", "L2", "R2", "START", "SELECT", "L3",   "Stick", "R3",    "Right stick"};
// The order on the lower panel: the face buttons, the D-pad, the shoulders, START/SELECT and the clicks, the sticks.
constexpr int item_order[item_count] = {iA, iB,  iX,  iY,     iUp,     iDown, iLeft, iRight, iL,
                                        iR, iL2, iR2, iStart, iSelect, iL3,   iR3,   iStick, iRStick};

// An item's name on screen: the D-pad's directions and the sticks in the owner's language, the keys as printed.
std::string item_label(int i) {
    const bool word = (i >= iUp && i <= iRight) || i == iStick || i == iRStick;
    return word ? kit::tr(item_names[i]) : item_names[i];
}

// The kit's button for an item (every one is a kit::PadButton since 2026-11-30), or Count for the sticks.
kit::PadButton pad_button(int i) {
    using P = kit::PadButton;
    static const P map[item_count] = {P::A, P::B,  P::X,  P::Y,     P::Up,     P::Down, P::Left,  P::Right, P::L,
                                      P::R, P::L2, P::R2, P::Start, P::Select, P::L3,   P::Count, P::R3,    P::Count};
    return map[i];
}

bool needs_pad(int i) {
    return i == iL2 || i == iR2 || i == iL3 || i == iStick || i == iR3 || i == iRStick;
}

Box stamp_box() {
    return {44, 372, 332, 56};
}

constexpr int stick_bins = 72;
// A stick let go settles near the middle; past this it drifts (the D-pad it doubles as answers from about half way).
constexpr double rest_limit = .2;
constexpr uint32_t rest_ms = 1500; // this long in one place, nothing else touched, before it counts as let go

struct Press {
    int item = 0;
    int held_ms = 0, gap_ms = -1; // since the press before, -1 for the first
};

// ---- Touch ------------------------------------------------------------------------------------------------------

constexpr int heat_cols = 16, heat_rows = 12, grid_cols = 8, grid_rows = 6;
constexpr size_t most_points = 2000; // of the strokes on each panel: every one is drawn again each frame
constexpr double bridge_most = 80;   // a square's size: a longer gap between two reports could hide a dead square
constexpr uint32_t stop_after = 3000;

struct Point {
    float x, y;
};

// ---- Screens ----------------------------------------------------------------------------------------------------

const char* pattern_names[] = {"White",      "Black",       "Red",          "Green",           "Blue",      "Grey 50%",
                               "Grey steps", "Smooth ramp", "Colour ramps", "Checker 1 pixel", "Checker 16"};
constexpr int pattern_count = int(sizeof(pattern_names) / sizeof(pattern_names[0]));

constexpr uint32_t leave_hold = 700; // a finger held this long on a full-screen pattern brings the page back

enum Target {
    OnTop,
    OnBottom,
    OnBoth
};

const char* target_names[] = {"Top", "Bottom", "Both"};

Box swatch_box(int i) { // 4 x 3: the patterns and the sync test
    const int col = i % 4, row = i / 4, g = 10, w = (592 - 3 * g) / 4, h = 70;
    return {24 + col * (w + g), 66 + row * (h + g), w, h};
}

Box target_box(int i) {
    const int w = 592 / 3;
    return {24 + i * w + 3, 330, w - 6, 50};
}

// ---- Sound ------------------------------------------------------------------------------------------------------

enum SoundId {
    sLeft,
    sRight,
    sBoth,
    sSweep,
    sRecord,
    sPlayBack,
    sListen,
    sound_count
};

const char* sound_names[sound_count] = {"Left", "Right", "Both", "Sweep", "Record 3 s", "Play back", "Listen"};

Box sound_box(int id) {
    if (id <= sSweep) {
        const int w = (592 - 30) / 4;
        return {24 + id * (w + 10), 96, w, 76};
    }
    const int k = id - sRecord, w = (592 - 20) / 3;
    return {24 + k * (w + 10), 236, w, 76};
}

constexpr double record_seconds = 3, tone_seconds = 1.2, sweep_seconds = 4;
constexpr double sweep_from = 100, sweep_to = 12000;

// ---- Rumble -----------------------------------------------------------------------------------------------------

constexpr int strength_steps[] = {25, 50, 75, 100};
constexpr int rumble_levels[] = {30, 60, 100};
constexpr int pattern_total = int(rgds::Haptic::Count);

// The launcher's names for the patterns, one shortened to fit its tile.
std::string haptic_name(int i) {
    return rgds::Haptic(i) == rgds::Haptic::Unfavourite ? "Unfavourite" : rgds::haptic_labels[size_t(i)];
}

Box strength_box(int i) {
    const int w = (592 - 30) / 4;
    return {24 + i * (w + 10), 66, w, 44};
}

Box haptic_box(int i) {
    const int col = i % 4, row = i / 4, g = 8, w = (592 - 3 * g) / 4, h = 46;
    return {24 + col * (w + g), 116 + row * (h + 5), w, h};
}

Box level_box(int i) {
    const int w = (592 - 20) / 3;
    return {24 + i * (w + 10), 372, w, 44};
}

// ---- Report -----------------------------------------------------------------------------------------------------

// Saved verdicts keep these numbers: Headphones and Battery (2026-12-01) came last.
enum Check {
    cButtons,
    cTouch,
    cScreens,
    cSpeakers,
    cMicrophone,
    cRumble,
    cHeadphones,
    cBattery,
    check_count
};

const char* check_names[check_count] = {"Buttons",    "Touch",  "Screens",    "Speakers",
                                        "Microphone", "Rumble", "Headphones", "Battery"};
const char* verdict_names[] = {"Not checked", "Works", "Problem"};

Box check_box(int i) {
    return {24, 62 + i * 44, 592, 40};
}

Box verdict_box(int i) {
    const Box b = check_box(i);
    return {b.x + b.w - 156, b.y + 5, 148, b.h - 10};
}

Box save_box() {
    return {24, 420, 256, 52};
}

Box more_box() {
    return {290, 420, 116, 52};
}

Box restart_box() {
    return {416, 420, 200, 52};
}

// "Did it work?" at the foot of a page: 0 Yes, 1 No.
constexpr int answer_ids = 300;

Box answer_box(int page, int i) {
    return {296 + i * 162, page == Screens ? 392 : 424, 158, page == Screens ? 48 : 50};
}

struct Control {
    Box box;
    int id;
};

// ---------------------------------------------------------------------------------------------------------------

class HwTest : public kit::App {
    // The Plus kernel exposes RX/RY even though only the left stick is fitted.
    const bool single_stick_ = [] {
        const char* model = std::getenv("RGDS_DEVICE_MODEL");
        return (model && std::string(model) == "rg-ds-plus") || hw::device_model() == "Anbernic RG DS Plus";
    }();

    // The RG DS has a right stick for certain: a dead one must not be taken for one that is not there.
    const bool right_stick_ = hw::device_model() == "Anbernic RG DS";

    bool fitted(int i) const { return !single_stick_ || (i != iR3 && i != iRStick); }

    Box item_box(int i) const {
        int slot = 0;
        while (slot < item_count && item_order[slot] != i) {
            slot++;
        }
        if (single_stick_ && i == iStick) {
            --slot;
        }
        const int col = slot % 4, row = slot / 4, gx = 10, gy = 6, w = (592 - 3 * gx) / 4, h = 50;
        const int x = 24 + col * (w + gx), y = 64 + row * (h + gy);
        return world_box({x, y, w, h}, {x + (row % 2 ? 5 : -5), y, w, h}, {x - 2, y, w + 4, h});
    }

public:
    int start_page = -1;

    void load(const kit::Store& s) override {
        page_ = int(std::clamp(s.integer("page", 0), 0L, long(page_count - 1)));
        tab_ = page_;
        const std::string t = s.get("ticked");
        for (int i = 0; i < item_count && i < int(t.size()); i++) {
            ticked_[i] = fitted(i) && t[size_t(i)] == '1';
        }
        stamped_ = s.integer("stamped", 0) != 0;
        for (int k = 0; k < 2; k++) {
            Surface& sf = surf_[k];
            const std::string pre = k ? "top_" : "";
            const std::string g = s.get(pre + "grid");
            for (int i = 0; i < grid_cols * grid_rows && i < int(g.size()); i++) {
                sf.grid[i] = g[size_t(i)] == '1';
            }
            sf.grid_done = s.integer(pre + "grid_done", 0) != 0;
            sf.max_fingers = int(s.integer(pre + "max_fingers", 0));
            sf.best_rate = s.number(pre + "touch_rate", 0);
            sf.jitter = s.number(pre + "jitter", -1);
            sf.heat.fill(0);
            const auto heat = s.list(pre + "heat");
            for (size_t i = 0; i < heat.size() && i < sf.heat.size(); i++) {
                sf.heat[i] = std::atoi(heat[i].c_str());
            }
        }
        for (int i = 0; i < check_count; i++) {
            manual_[i] = int(s.integer("verdict." + std::to_string(i), -1));
        }
        mic_peak_db_ = s.number("mic_peak_db", -200);
        for (int k = 0; k < (single_stick_ ? 1 : 2); k++) {
            const std::string suffix = k ? "_r" : "";
            sticks_[k].range = s.number("stick_range" + suffix, -1);
            sticks_[k].round = s.number("stick_round" + suffix, -1);
            // A rest saved before 2026-12-22 can be a thumb that held the stick: measured again, not judged.
            sticks_[k].settled = s.integer("stick_settled" + suffix, 0) != 0;
            sticks_[k].rest = sticks_[k].settled ? s.number("stick_rest" + suffix, -1) : -1;
        }
        played_ = int(s.integer("played", 0));
        jack_played_ = int(s.integer("jack_played", 0));
        patterns_seen_ = int(s.integer("patterns_seen", 0));
        haptics_played_ = int(s.integer("haptics_played", 0));
        strength_ = int(std::clamp(s.integer("strength", 1), 0L, 3L));
        jack_seen_ = int(s.integer("jack_seen", 0));
    }

    void save(kit::Store& s) const override {
        s.set("page", page_);
        std::string t;
        for (bool b : ticked_) {
            t += b ? '1' : '0';
        }
        s.set("ticked", t);
        s.set("stamped", stamped_);
        for (int k = 0; k < 2; k++) {
            const Surface& sf = surf_[k];
            const std::string pre = k ? "top_" : "";
            std::string g;
            for (bool b : sf.grid) {
                g += b ? '1' : '0';
            }
            s.set(pre + "grid", g);
            s.set(pre + "grid_done", sf.grid_done);
            s.set(pre + "max_fingers", sf.max_fingers);
            s.set(pre + "touch_rate", sf.best_rate);
            s.set(pre + "jitter", sf.jitter);
            std::vector<std::string> heat;
            for (int v : sf.heat) {
                heat.push_back(std::to_string(v));
            }
            s.set_list(pre + "heat", heat);
        }
        for (int i = 0; i < check_count; i++) {
            s.set("verdict." + std::to_string(i), manual_[i]);
        }
        s.set("mic_peak_db", mic_peak_db_);
        for (int k = 0; k < (single_stick_ ? 1 : 2); k++) {
            const std::string suffix = k ? "_r" : "";
            s.set("stick_range" + suffix, sticks_[k].range);
            s.set("stick_round" + suffix, sticks_[k].round);
            s.set("stick_rest" + suffix, sticks_[k].rest);
            s.set("stick_settled" + suffix, sticks_[k].settled);
        }
        s.set("played", played_);
        s.set("jack_played", jack_played_);
        s.set("patterns_seen", patterns_seen_);
        s.set("haptics_played", haptics_played_);
        s.set("strength", strength_);
        s.set("jack_seen", jack_seen_);
        // The report goes with every save, so Home (SIGTERM) leaves one behind as well.
        write_report();
    }

    void update(const kit::Input& in, double dt) override;
    void draw_top(Canvas& c) override;
    void draw_bottom(Canvas& c) override;

    // The system's own keys, as SDL sees them (2026-12-01: through the kit's raw hook, no event watch of our own).
    void raw_event(const kit::RawEvent& r) override {
        if (r.type == SDL_KEYDOWN) {
            if (r.code == SDLK_VOLUMEUP) {
                keys_.volume_up = true;
            }
            if (r.code == SDLK_VOLUMEDOWN) {
                keys_.volume_down = true;
            }
            if (r.code == SDLK_POWER) {
                keys_.power = true;
            }
            if (r.code == SDLK_AC_HOME) {
                keys_.home = true;
            }
        }
        if (r.type == SDL_CONTROLLERBUTTONDOWN && r.code == SDL_CONTROLLER_BUTTON_GUIDE) {
            keys_.home = true;
        }
    }

private:
    hw::Sdl sdl_;
    hw::Pad pad_;
    bool audio_was_open_ = false;
    rgds::Haptics motor_;
    bool started_ = false;
    const bool pretend_pad_ = std::getenv("RGDS_HWTEST_PAD") != nullptr; // tests: the scripts' events are a pad's

    struct SystemKeys {
        bool home = false, power = false, volume_up = false, volume_down = false;
    } keys_;

    int page_ = 0;
    double tab_ = 0;
    int focus_ = 0;
    bool show_focus_ = false;

    // Buttons.
    bool down_[item_count] = {}, ticked_[item_count] = {};
    uint32_t down_at_[item_count] = {};
    std::vector<Press> log_;
    uint32_t last_press_ = 0;
    bool any_press_ = false, stamped_ = false, has_pad_ = false;
    uint32_t pad_looked_ = 0;

    // The two sticks (0 left, 1 right): where each is, how far it reached all round, and what that measures.
    struct Stick {
        double x = 0, y = 0;
        std::array<double, stick_bins> reach{};
        std::vector<Point> trail;
        double range = -1, round = -1, rest = -1;
        bool settled = false;            // `rest` was read while it was let go
        double still_x = 0, still_y = 0; // where it has stayed since still_since (0: not moved yet)
        uint32_t still_since = 0;
    } sticks_[2];

    int last_stick_ = 0; // the one moved last, drawn on top
    double hold_flash_[item_count] = {};

    // Touch: each panel's touchscreen (0 the lower panel, 1 the upper one, which the RG DS has; the Plus has not).
    struct Surface {
        std::vector<std::vector<Point>> strokes;
        std::map<std::pair<int64_t, int64_t>, size_t> live;                                // (device, finger) -> stroke
        std::map<std::pair<int64_t, int64_t>, std::vector<std::array<double, 3>>> history; // ms, x, y
        std::map<std::pair<int64_t, int64_t>, uint32_t> down_at;
        std::array<int, heat_cols * heat_rows> heat{};
        bool grid[grid_cols * grid_rows] = {}, grid_done = false;
        std::vector<Point> fingers;
        int max_fingers = 0;
        double rate = 0, best_rate = 0, jitter = -1;
        size_t points = 0;
    } surf_[2];

    bool grid_mode_ = false;
    uint32_t grid_at_ = 0;    // the last new square
    bool stop_shown_ = false; // the square test's way out by touch
    int stop_cell_ = -1;      // the square it is on

    // Screens.
    int pattern_ = 0, target_ = OnTop, patterns_seen_ = 0, sync_ = 0; // 0 off, 1 side by side, 2 over the hinge
    uint32_t pattern_at_ = 0, sync_at_ = 0;
    uint32_t seen_mask_ = 0;
    uint32_t held_at_ = 0; // a finger on a full-screen pattern: since when (0: none, or already used)
    bool left_by_hold_ = false;

    // Sound.
    int playing_ = -1; // a SoundId while something plays
    uint32_t play_at_ = 0;
    double play_seconds_ = 0;
    int played_ = 0;      // bits: 1 left, 2 right, 4 sweep, 8 playback, 16 both together
    int jack_played_ = 0; // the same while headphones were plugged in: it says nothing about the speakers
    int asked_ = -1;      // the check the Sound page asks about
    int mic_ = 0;         // 0 off, 1 recording, 2 listening
    uint32_t mic_at_ = 0; // when recording or listening started
    std::vector<float> rec_, wave_;
    std::vector<float> history_; // the level, one value a step, for the strip
    double level_db_ = -120, peak_hold_db_ = -120, mic_peak_db_ = -200;
    std::string sound_note_;
    bool sound_note_ok_ = false; // the note is news, not a fault
    hw::Jack jack_;
    int jack_seen_ = 0; // bits: 1 seen plugged in, 2 seen out
    uint32_t jack_read_at_ = 0;

    // Rumble.
    int strength_ = 1, haptic_ = -1, level_ = -1, haptics_played_ = 0;
    uint32_t haptic_at_ = 0;
    bool release_due_ = false;
    std::string flying_label_;

    // Battery.
    struct Sample {
        double t, capacity, amps, volts, celsius;
    };

    std::vector<Sample> samples_;
    std::vector<hw::Supply> supplies_;
    hw::Lid lid_;
    uint32_t sampled_at_ = 0, battery_since_ = 0;
    bool sampled_ = false;
    int series_ = 0;

    // Report.
    int manual_[check_count] = {-1, -1, -1, -1, -1, -1, -1, -1};
    std::string saved_path_;
    mutable std::string report_; // as shown on the upper panel, made again at most once a second
    mutable uint32_t report_at_ = 0;
    int report_scroll_ = 0;      // lines scrolled on the upper panel
    int report_drag_from_ = -1;  // the scroll a finger on the upper panel started from
    uint32_t confirm_until_ = 0; // Start over waits for a second press until then

    // ---- shared ----------------------------------------------------------------------------------------------
    void start() {
        started_ = true;
        if (start_page >= 0) {
            page_ = std::clamp(start_page, 0, page_count - 1), tab_ = page_;
        }
        sdl_.load();
        pad_.find(sdl_);
        has_pad_ = pad_.controller != nullptr || pretend_pad_;
        enter(page_);
    }

    void go(int page) {
        page = (page + page_count) % page_count;
        if (page == page_) {
            return;
        }
        leave(page_);
        page_ = page;
        focus_ = 0;
        haptic(Haptic::Select);
        enter(page_);
        save_soon();
        redraw();
    }

    void enter(int page) {
        if (page == Battery) {
            sampled_ = false;
            battery_since_ = now();
        }
        if (page == Screens) {
            pattern_at_ = now();
            held_at_ = 0;
        }
        if (page == Buttons) {
            for (auto& st : sticks_) {
                st.still_since = 0; // what it did meanwhile was not seen
            }
        }
        if (page == Sound) {
            jack_read_at_ = 0; // read the jack now
            read_jack();
            asked_ = -1;
            for (int check : {cMicrophone, cHeadphones, cSpeakers}) {
                if (answerable(check) && manual_[check] < 1) {
                    asked_ = check; // the speakers first
                }
            }
        }
        if (page == Report) {
            report_scroll_ = 0;
            report_.clear();
            read_jack();
            supplies_ = hw::read_supplies(); // the Battery verdict
        }
        confirm_until_ = 0;
    }

    void leave(int page) {
        if (page == Sound) {
            stop_sounds();
            stop_recording();
            playing_ = -1;
            mic_ = 0;
        }
        if (page == Rumble) {
            motor_.stop(), haptic_ = level_ = -1;
        }
        if (page == Screens) {
            sync_ = 0;
        }
        if (page == Touch) {
            grid_mode_ = false;
        }
    }

    // What moves on its own, and on which panel (2026-12-01: only that panel is drawn again each frame).
    bool live_page() const {
        return (page_ == Sound && (playing_ >= 0 || mic_)) || (page_ == Screens && sync_) ||
               (page_ == Rumble && (haptic_ >= 0 || level_ >= 0));
    }

    bool live_both() const { return page_ == Screens && sync_; }

    // ---- did it work? ----------------------------------------------------------------------------------------
    // What only a person can tell is asked once there was enough to see, hear or feel.
    bool answerable(int check) const {
        switch (check) {
        case cScreens:
            return patterns_seen_ >= 3;
        case cSpeakers:
            return (played_ & 3) == 3;
        case cHeadphones:
            return (jack_played_ & 3) == 3;
        case cMicrophone:
            return (played_ | jack_played_) & 8 || mic_peak_db_ > -150;
        case cRumble:
            return haptics_played_ > 0;
        default:
            return false;
        }
    }

    // The check the page asks about now, -1 for none.
    int question() const {
        const int check = page_ == Screens  ? (sync_ || target_ != OnTop ? -1 : int(cScreens))
                          : page_ == Sound  ? (mic_ ? -1 : asked_)
                          : page_ == Rumble ? int(cRumble)
                                            : -1;
        return check >= 0 && answerable(check) ? check : -1;
    }

    void answer(int i) {
        const int check = question();
        if (check < 0) {
            return;
        }
        const int value = i ? 2 : 1;
        manual_[check] = manual_[check] == value ? -1 : value; // the same answer again takes it back
        haptic(manual_[check] < 0 ? Haptic::Back : Haptic::Select);
        save_soon();
        redraw();
    }

    // START says yes and SELECT no, wherever the focus is.
    void answer_keys(const kit::Input& in) {
        if (in.pressed(Button::Start)) {
            answer(0);
        } else if (in.pressed(Button::Select)) {
            answer(1);
        }
    }

    std::vector<Control> controls() const {
        std::vector<Control> cs;
        switch (page_) {
        case Touch:
            if (!grid_mode_) {
                cs = {{clear_box(), 0}, {grid_button_box(), 1}};
            }
            break;
        case Sound:
            for (int i = 0; i < sound_count; i++) {
                cs.push_back({sound_box(i), i});
            }
            break;
        case Rumble:
            for (int i = 0; i < 4; i++) {
                cs.push_back({strength_box(i), 100 + i});
            }
            for (int i = 0; i < pattern_total; i++) {
                cs.push_back({haptic_box(i), i});
            }
            for (int i = 0; i < 3; i++) {
                cs.push_back({level_box(i), 200 + i});
            }
            break;
        case Battery:
            for (int i = 0; i < 4; i++) {
                cs.push_back({series_box(i), i});
            }
            break;
        case Report:
            for (int i = 0; i < check_count; i++) {
                cs.push_back({check_box(i), i});
            }
            cs.push_back({save_box(), 10});
            cs.push_back({more_box(), 12});
            cs.push_back({restart_box(), 11});
            break;
        default:
            break;
        }
        if (page_ != Screens && question() >= 0) { // on Screens the D-pad steps the patterns
            cs.push_back({answer_box(page_, 0), answer_ids});
            cs.push_back({answer_box(page_, 1), answer_ids + 1});
        }
        return cs;
    }

    void move_focus(int dx, int dy) {
        const auto cs = controls();
        if (cs.empty()) {
            return;
        }
        if (!show_focus_) {
            show_focus_ = true;
            focus_ = std::clamp(focus_, 0, int(cs.size()) - 1);
            redraw(Screen::Bottom);
            return;
        }
        focus_ = std::clamp(focus_, 0, int(cs.size()) - 1);
        const Box& f = cs[size_t(focus_)].box;
        const double fx = f.x + f.w / 2.0, fy = f.y + f.h / 2.0;
        int best = -1;
        double score = 1e18;
        for (int i = 0; i < int(cs.size()); i++) {
            if (i == focus_) {
                continue;
            }
            const Box& b = cs[size_t(i)].box;
            const double vx = b.x + b.w / 2.0 - fx, vy = b.y + b.h / 2.0 - fy;
            const double along = vx * dx + vy * dy, across = std::abs(vx * dy - vy * dx);
            if (along <= 4) {
                continue;
            }
            const double s = along + 2.5 * across;
            if (s < score) {
                score = s, best = i;
            }
        }
        if (best < 0) {
            haptic(Haptic::Edge);
        } else {
            focus_ = best, haptic(Haptic::Tick);
        }
        redraw(Screen::Bottom);
    }

    void pad_focus(const kit::Input& in) {
        if (in.pressed(Button::Up)) {
            move_focus(0, -1);
        }
        if (in.pressed(Button::Down)) {
            move_focus(0, 1);
        }
        if (in.pressed(Button::Left)) {
            move_focus(-1, 0);
        }
        if (in.pressed(Button::Right)) {
            move_focus(1, 0);
        }
        if (in.pressed(Button::A)) {
            const auto cs = controls();
            if (!cs.empty()) {
                show_focus_ = true;
                activate(cs[size_t(std::clamp(focus_, 0, int(cs.size()) - 1))].id);
            }
        }
    }

    int tapped_control(const kit::Input& in) const {
        if (!in.touch.tap()) {
            return -1;
        }
        for (const auto& c : controls()) {
            if (c.box.contains(in.touch.x, in.touch.y)) {
                return c.id;
            }
        }
        return -1;
    }

    void focus_on(int id) {
        const auto cs = controls();
        for (int i = 0; i < int(cs.size()); i++) {
            if (cs[size_t(i)].id == id) {
                focus_ = i;
            }
        }
    }

    bool focused(int id) const {
        if (!show_focus_) {
            return false;
        }
        const auto cs = controls();
        return focus_ >= 0 && focus_ < int(cs.size()) && cs[size_t(focus_)].id == id;
    }

    void activate(int id);

    // ---- pages -----------------------------------------------------------------------------------------------
    void update_buttons(const kit::Input& in);
    void update_touch(const kit::Input& in);
    void update_screens(const kit::Input& in);
    void update_sound(const kit::Input& in);
    void update_rumble(const kit::Input& in);
    void update_battery(const kit::Input& in);
    void update_report(const kit::Input& in);

    void press_item(int i, bool down, uint32_t t);

    bool lr_captured() const {
        // L and R turn the pages, except on the Buttons page until they are ticked themselves (2026-12-01: not until
        // the whole list was, which kept a tester whose L3 or touch failed on this page).
        return page_ == Buttons && !checklist_done() && !(ticked_[iL] && ticked_[iR]);
    }

    bool checklist_done() const {
        for (int i = 0; i < item_count; i++) {
            if (required(i) && !ticked_[i]) {
                return false;
            }
        }
        return true;
    }

    // The right stick and R3 count on the RG DS, which has them (2026-12-22: a dead one was never asked for). On a model
    // not known here they count once they show themselves (an axis moved or R3 pressed): the pad reports right-stick
    // axes whether or not a second stick is fitted, and a missing one must not block the list.
    bool required(int i) const {
        if (i == iR3 || i == iRStick) {
            return fitted(i) && has_pad_ && (right_stick_ || right_seen_ || ticked_[iR3] || ticked_[iRStick]);
        }
        return has_pad_ || !needs_pad(i);
    }

    // A stick that stays off the middle when let go (-1 none). Read again whenever it rests, so a thumb that held it
    // clears itself.
    int drifting() const {
        for (int k = 0; k < (single_stick_ ? 1 : 2); k++) {
            if (sticks_[k].settled && sticks_[k].rest > rest_limit) {
                return k;
            }
        }
        return -1;
    }

    // Every stick on the list was seen let go, near the middle: the stamp waits for it.
    bool sticks_rest() const {
        for (int k = 0; k < 2; k++) {
            if (required(k ? iRStick : iStick) && !sticks_[k].settled) {
                return false;
            }
        }
        return drifting() < 0;
    }

    bool buttons_work() const { return checklist_done() && sticks_rest(); }

    bool right_seen_ = false;

    int ticked_count() const {
        int n = 0;
        for (int i = 0; i < item_count; i++) {
            n += required(i) && ticked_[i];
        }
        return n;
    }

    int required_count() const {
        int n = 0;
        for (int i = 0; i < item_count; i++) {
            n += required(i);
        }
        return n;
    }

    void stamp();
    void stick_stats(Stick& st);
    void update_stick(Stick& st, double x, double y, uint32_t t, int item, bool& changed);

    void take_touch(int panel, const std::vector<kit::TouchPoint>& samples, const std::vector<kit::TouchPoint>& fingers,
                    uint32_t t);
    void paint(int panel, double x, double y);
    void grid_finished(int panel);
    void update_stop(const kit::Input& in);

    bool top_touch() const { return has_top_touch(); }

    bool touch_done() const { return surf_[0].grid_done && (!top_touch() || surf_[1].grid_done); }

    Box clear_box() const { return {388, 428, 108, 44}; }

    Box grid_button_box() const { return {504, 428, 112, 44}; }

    void read_jack() {
        const bool was = jack_.plugged, had = jack_.readable;
        jack_ = hw::read_jack();
        if (!jack_.readable) {
            return;
        }
        const int seen = jack_seen_ | (jack_.plugged ? 1 : 2);
        if (seen != jack_seen_ || was != jack_.plugged || !had) {
            jack_seen_ = seen;
            save_soon();
            redraw();
        }
    }

    void play(int id);
    void mic(int mode);
    void meter(const std::vector<float>& fresh);

    void play_haptic(int i);
    std::vector<std::array<double, 3>> pulses(int i) const; // start ms, length ms, drive 0-1

    Box series_box(int i) const {
        const int w = (592 - 30) / 4;
        return {24 + i * (w + 10), 92, w, 48};
    }

    void sample_power();

    int verdict(int i) const;
    std::string detail(int i, bool translated = false) const; // the report file keeps English
    std::string report_text() const;
    bool write_report() const;

    int report_lines() const {
        std::istringstream lines(shown_report());
        int n = 0;
        for (std::string line; std::getline(lines, line);) {
            n++;
        }
        return n;
    }

    static int report_rows() { return 18; } // lines the paper on the upper panel shows

    // The upper panel's copy: it was made (the power supplies and the lid read) for every frame drawn.
    const std::string& shown_report() const {
        if (report_.empty() || now() - report_at_ >= 1000) {
            report_ = report_text();
            report_at_ = now();
        }
        return report_;
    }

    void save_report();
    void start_over();
    void scroll_report();

    // ---- drawing ---------------------------------------------------------------------------------------------
    void header(Canvas& c, const std::string& right = "", bool right_accent = false) const;
    void hints(Canvas& c, const std::vector<kit::Hint>& hs) const;
    void tabs(Canvas& c) const;
    void tile(Canvas& c, const Box& b, const std::string& label, bool lit, bool focus, const std::string& sub = "",
              double press = 0, int size = 20) const;
    void ring_focus(Canvas& c, const Box& b, int r = 16) const;
    void note(Canvas& c, const Box& b, const std::string& title, const std::string& body) const;
    void draw_stamp(Canvas& c, const Box& at, int alpha) const;
    void draw_question(Canvas& c) const;
    void chip_flight(Canvas& c, const Box& at, const std::string& label, double t) const;

    void top_buttons(Canvas& c) const;
    void bottom_buttons(Canvas& c) const;
    void draw_device(Canvas& c, const Box& d) const;
    void draw_stick(Canvas& c, int cx, int cy, int r) const;
    void top_touch(Canvas& c) const;

    static int cell_at(int x, int y) {
        return std::clamp(y * grid_rows / 480, 0, grid_rows - 1) * grid_cols +
               std::clamp(x * grid_cols / 640, 0, grid_cols - 1);
    }

    void draw_grid(Canvas& c, const Surface& sf, bool painting) const;
    void bottom_touch(Canvas& c) const;
    void draw_pattern(Canvas& c, int pattern) const;
    void draw_sync(Canvas& c, Screen s) const;
    void pattern_caption(Canvas& c) const;

    // Longer where it also says how to leave.
    uint32_t caption_ms() const { return target_ == OnTop ? 1700 : 2700; }

    void top_screens(Canvas& c) const;
    void bottom_screens(Canvas& c) const;
    void top_sound(Canvas& c) const;
    void bottom_sound(Canvas& c) const;
    void top_rumble(Canvas& c) const;
    void bottom_rumble(Canvas& c) const;
    void top_battery(Canvas& c) const;
    void bottom_battery(Canvas& c) const;
    void top_report(Canvas& c) const;
    void bottom_report(Canvas& c) const;
};

// ---------------------------------------------------------------------------------------------------------------
// The step.

void HwTest::update(const kit::Input& in, double dt) {
    if (!started_) {
        start();
    }
    // L and R turn the pages, except while the button checklist is still listening for them.
    if (!lr_captured()) {
        if (in.pressed(Button::L)) {
            go(page_ - 1);
        } else if (in.pressed(Button::R)) {
            go(page_ + 1);
        }
    }
    // The tabs.
    const bool tabs_shown = !(page_ == Touch && grid_mode_) && !(page_ == Screens && (sync_ || target_ != OnTop));
    if (tabs_shown && in.touch.tap() && tab_track().contains(in.touch.x, in.touch.y)) {
        for (int i = 0; i < page_count; i++) {
            if (tab_box(i).contains(in.touch.x, in.touch.y)) {
                go(i);
            }
        }
    } else {
        if (in.touch.began) {
            show_focus_ = false;
        }
        switch (page_) {
        case Buttons:
            update_buttons(in);
            break;
        case Touch:
            update_touch(in);
            break;
        case Screens:
            update_screens(in);
            break;
        case Sound:
            update_sound(in);
            break;
        case Rumble:
            update_rumble(in);
            break;
        case Battery:
            update_battery(in);
            break;
        case Report:
            update_report(in);
            break;
        default:
            break;
        }
    }
    // The tab pill glides to its page.
    if (tab_ != page_) {
        if (!animations()) {
            tab_ = page_;
        } else {
            kit::approach(tab_, page_, dt, .06, .01);
        }
        redraw(Screen::Bottom);
        animate();
    }
    bool flashing = false;
    for (auto& f : hold_flash_) {
        if (f > 0) {
            if (!animations()) {
                f = 0;
            } else {
                kit::approach(f, 0, dt, .12, .02);
            }
            flashing = true;
        }
    }
    if (flashing) {
        redraw();
        animate();
    }
    motor_.poll();
    if (live_page()) {
        // What moves is on the upper panel (the sync sweep is on both); the lower one is drawn when it changes.
        if (live_both()) {
            redraw();
        } else {
            redraw(Screen::Top);
        }
        animate();
    }
}

// ---- Buttons ----------------------------------------------------------------------------------------------------

void HwTest::press_item(int i, bool down, uint32_t t) {
    if (down) {
        down_[i] = true;
        down_at_[i] = t;
        return;
    }
    down_[i] = false;
    Press p;
    p.item = i;
    p.held_ms = int(t - down_at_[i]);
    p.gap_ms = any_press_ ? int(down_at_[i] - last_press_) : -1;
    last_press_ = down_at_[i];
    any_press_ = true;
    log_.push_back(p);
    if (log_.size() > 6) {
        log_.erase(log_.begin());
    }
    hold_flash_[i] = 1;
    if (!ticked_[i]) {
        ticked_[i] = true;
        haptic(Haptic::Key);
        save_soon();
        if (buttons_work()) {
            stamp();
        }
    }
}

void HwTest::stamp() {
    if (stamped_ || flying()) {
        return;
    }
    kit::Flight f;
    f.from_screen = Screen::Bottom;
    f.from = {170, 150, 300, 70};
    f.to_screen = Screen::Top;
    f.to = stamp_box();
    f.seconds = .6;
    f.arc = -60;
    f.draw = [this](Canvas& c, const Box& at, double t) {
        draw_stamp(c, at, int(255 * std::min(1.0, .3 + t * 2)));
    };
    f.landed = [this] {
        if (!buttons_work()) {
            return;
        }
        stamped_ = true;
        haptic(Haptic::Select);
        toast(tr("Every button works"), 1);
        save_soon();
        redraw();
    };
    fly(f);
}

void HwTest::update_buttons(const kit::Input& in) {
    const uint32_t t = now();
    if (!has_pad_ && t - pad_looked_ > 1000) {
        pad_looked_ = t;
        pad_.find(sdl_);
        has_pad_ = pad_.controller != nullptr || pretend_pad_;
        if (has_pad_) {
            redraw();
        }
    }
    bool changed = false;
    // Every button from the kit's events (2026-12-01: L2/R2/L3 were polled from SDL, which missed a quick click).
    // The D-pad entries are the D-pad alone, not the stick.
    for (int i = 0; i < item_count; i++) {
        if (!fitted(i)) {
            continue;
        }
        const kit::PadButton b = pad_button(i);
        if (b == kit::PadButton::Count) {
            continue;
        }
        const bool now_down = in.pad_held(b);
        // A press and release within one step (a quick tap, a test script) still counts.
        const bool tap = in.pad_pressed(b) && !now_down && !down_[i];
        if (now_down != down_[i]) {
            press_item(i, now_down, t);
            changed = true;
        } else if (tap) {
            press_item(i, true, t);
            press_item(i, false, t);
            changed = true;
        }
    }
    if (has_pad_) {
        // A finger on a panel or a button held (L3 leans on its stick): the hand is still on it.
        if (in.touch.down || in.top_touch.down ||
            std::any_of(std::begin(down_), std::end(down_), [](bool b) { return b; })) {
            for (auto& st : sticks_) {
                st.still_since = st.still_since ? std::max(1u, t) : 0;
            }
        }
        update_stick(sticks_[0], in.stick_x, in.stick_y, t, iStick, changed);
        if (!single_stick_) {
            update_stick(sticks_[1], in.right_x, in.right_y, t, iRStick, changed);
        }
        if (!single_stick_ && !right_seen_ && (std::fabs(in.right_x) > .5f || std::fabs(in.right_y) > .5f)) {
            right_seen_ = true;
            changed = true;
        }
    }
    if (stamped_ && !buttons_work()) {
        stamped_ = false; // a stick found since, one that drifts, or a list from before the sticks' rest was asked for
        changed = true;
        save_soon();
    }
    if (buttons_work()) {
        stamp();
    }
    if (changed) {
        redraw();
    }
    if (in.touch.tap()) {
        // A tap on an item that the hardware cannot report here explains why.
        for (int i = 0; i < item_count; i++) {
            if (fitted(i) && item_box(i).contains(in.touch.x, in.touch.y) && !required(i)) {
                toast(fill(tr("Only the handheld's own pad reports {0}"), {item_label(i)}), 2);
            }
        }
    }
}

void HwTest::update_stick(Stick& st, double x, double y, uint32_t t, int item, bool& changed) {
    if (std::abs(x - st.x) > .004 || std::abs(y - st.y) > .004) {
        st.x = x, st.y = y;
        const double r = std::hypot(x, y);
        const double a = std::atan2(y, x);
        const int bin = int(std::floor((a + M_PI) / (2 * M_PI) * stick_bins)) % stick_bins;
        st.reach[size_t(bin)] = std::max(st.reach[size_t(bin)], r);
        st.trail.push_back({float(x), float(y)});
        if (st.trail.size() > 90) {
            st.trail.erase(st.trail.begin());
        }
        if (!st.still_since || std::hypot(x - st.still_x, y - st.still_y) > .03) {
            st.still_since = std::max(1u, t), st.still_x = x, st.still_y = y;
            if (st.settled && st.rest > rest_limit) {
                st.settled = false; // it was a thumb, or it is read again in a moment
            }
        }
        stick_stats(st);
        last_stick_ = item == iRStick ? 1 : 0;
        changed = true;
    }
    // In one place for a while with nothing else touched: let go, and this is how far off centre it settles, wherever
    // that is (2026-12-22: past .3 it was not read at all, so the worst drift went unsaid). A stick pushed all the way
    // is a thumb's doing.
    if (st.still_since) {
        const double rest = std::hypot(st.x, st.y);
        const uint32_t still = t - st.still_since;
        if (still < rest_ms) {
            wake_in(int(rest_ms - still) + 1);
        } else if (rest < .9 && (!st.settled || std::abs(rest - st.rest) > .002)) {
            st.rest = rest, st.settled = true, changed = true;
            save_soon();
        }
    }
    int reached = 0;
    for (double r : st.reach) {
        reached += r >= .8;
    }
    if (reached >= stick_bins - 6 && !ticked_[item]) {
        ticked_[item] = true;
        hold_flash_[item] = 1;
        haptic(Haptic::Key);
        save_soon();
        changed = true;
    }
}

void HwTest::stick_stats(Stick& st) {
    double sum = 0, lo = 9, hi = 0;
    int n = 0;
    for (double r : st.reach) {
        if (r >= .5) {
            sum += r, n++, lo = std::min(lo, r), hi = std::max(hi, r);
        }
    }
    if (n < stick_bins / 2) {
        return;
    }
    const double mean = sum / n;
    double var = 0;
    for (double r : st.reach) {
        if (r >= .5) {
            var += (r - mean) * (r - mean);
        }
    }
    st.range = std::min(1.0, mean);
    st.round = std::sqrt(var / n) / mean;
}

// ---- Touch ------------------------------------------------------------------------------------------------------

void HwTest::paint(int panel, double x, double y) {
    Surface& sf = surf_[panel];
    const int hc = std::clamp(int(x / (640.0 / heat_cols)), 0, heat_cols - 1);
    const int hr = std::clamp(int(y / (480.0 / heat_rows)), 0, heat_rows - 1);
    sf.heat[size_t(hr * heat_cols + hc)]++;
    if (!grid_mode_ || sf.grid_done) {
        return;
    }
    const int gc = std::clamp(int(x / (640.0 / grid_cols)), 0, grid_cols - 1);
    const int gr = std::clamp(int(y / (480.0 / grid_rows)), 0, grid_rows - 1);
    bool& cell = sf.grid[gr * grid_cols + gc];
    if (cell) {
        return;
    }
    cell = true;
    grid_at_ = now();
    haptic(Haptic::Tick);
    for (bool b : sf.grid) {
        if (!b) {
            return;
        }
    }
    grid_finished(panel);
}

// Every square of a panel answered: the result rises to the map above (the lower panel) or shows where it is (the
// upper one), and the grid lets go once both panels are done.
void HwTest::grid_finished(int panel) {
    Surface& sf = surf_[panel];
    sf.grid_done = true;
    const std::string what = panel ? tr("Every square on the top screen responds") : tr("Every square responds");
    auto landed = [this, what] {
        haptic(Haptic::Select);
        toast(what, 1);
        if (touch_done()) {
            grid_mode_ = false;
        }
        save_soon();
        redraw();
    };
    if (panel) {
        landed();
        return;
    }
    kit::Flight f;
    f.from_screen = Screen::Bottom;
    f.from = {170, 205, 300, 70};
    f.to = {170, 205, 300, 70};
    f.seconds = .6;
    f.arc = 0;
    f.draw = [this, what](Canvas& c, const Box& at, double t) {
        chip_flight(c, at, what, t);
    };
    f.landed = landed;
    fly(f);
}

void HwTest::take_touch(int panel, const std::vector<kit::TouchPoint>& samples,
                        const std::vector<kit::TouchPoint>& fingers, uint32_t t) {
    Surface& sf = surf_[panel];
    bool used = false;
    for (const auto& p : samples) {
        const auto key = std::make_pair(p.device, p.finger);
        auto it = sf.live.find(key);
        if (p.phase == 0 || it == sf.live.end()) {
            sf.strokes.push_back({});
            it = sf.live.insert_or_assign(key, sf.strokes.size() - 1).first;
            sf.history[key].clear();
            sf.down_at[key] = p.ms;
        }
        auto& stroke = sf.strokes[it->second];
        // Between two reports a little apart (a quick swipe) the squares passed over count too; not over a gap that
        // could hold a dead one (2026-12-22: two reports at a panel's ends painted all between).
        if (const auto& h = sf.history[key]; !h.empty()) {
            const double lx = h.back()[1], ly = h.back()[2], d = std::hypot(p.x - lx, p.y - ly);
            const int steps = d <= bridge_most ? int(d / 16) : 0;
            for (int k = 1; k <= steps; k++) {
                paint(panel, lx + (p.x - lx) * k / (steps + 1), ly + (p.y - ly) * k / (steps + 1));
            }
        }
        if (stroke.empty() || p.phase == 2 || std::hypot(p.x - stroke.back().x, p.y - stroke.back().y) >= 3) {
            stroke.push_back({float(p.x), float(p.y)});
            sf.points++;
        }
        paint(panel, p.x, p.y);
        if (p.phase != 2) {
            auto& h = sf.history[key];
            h.push_back({double(p.ms), p.x, p.y});
            while (!h.empty() && p.ms - h.front()[0] > 1500) {
                h.erase(h.begin());
            }
        } else {
            sf.live.erase(key);
            sf.history.erase(key);
            sf.down_at.erase(key);
        }
        used = true;
    }
    sf.fingers.clear();
    for (const auto& f : fingers) {
        sf.fingers.push_back({float(f.x), float(f.y)});
    }
    sf.max_fingers = std::max(sf.max_fingers, int(fingers.size()));
    // Strokes end when their finger lifts (or the kit no longer has it).
    for (auto it = sf.live.begin(); it != sf.live.end();) {
        const bool alive = std::any_of(fingers.begin(), fingers.end(), [&](const kit::TouchPoint& f) {
            return f.device == it->first.first && f.finger == it->first.second;
        });
        if (!alive) {
            sf.history.erase(it->first);
            sf.down_at.erase(it->first);
            it = sf.live.erase(it);
        } else {
            ++it;
        }
    }
    // The report rate: per finger (two fingers used to count double), the moves it reported in the last second. A
    // finger held still reports nothing (the input core drops repeated positions), so the rate is of a moving one.
    sf.rate = 0;
    for (const auto& [key, h] : sf.history) {
        int n = 0;
        for (const auto& e : h) {
            n += t - uint32_t(e[0]) <= 1000;
        }
        sf.rate = std::max(sf.rate, double(n));
    }
    sf.best_rate = std::max(sf.best_rate, sf.rate);
    // Jitter: one finger, its reports of the last second all within 4 units of their middle: how much they wander.
    // A finger held still for a while with no report at all does not wander: 0.
    if (sf.history.size() == 1) {
        const auto& [key, h] = *sf.history.begin();
        std::vector<const std::array<double, 3>*> recent;
        for (const auto& e : h) {
            if (t - uint32_t(e[0]) <= 1000) {
                recent.push_back(&e);
            }
        }
        const uint32_t since_down = t - sf.down_at[key];
        if (recent.size() >= 3) {
            double mx = 0, my = 0;
            for (auto* e : recent) {
                mx += (*e)[1], my += (*e)[2];
            }
            mx /= double(recent.size()), my /= double(recent.size());
            double worst = 0, sq = 0;
            for (auto* e : recent) {
                const double d = std::hypot((*e)[1] - mx, (*e)[2] - my);
                worst = std::max(worst, d), sq += d * d;
            }
            if (worst < 4) {
                sf.jitter = std::sqrt(sq / double(recent.size()));
            }
        } else if (!h.empty() && since_down > 800 && t - uint32_t(h.back()[0]) > 600 && sf.jitter < 0) {
            sf.jitter = 0;
        }
    }
    // Keep the drawing bounded: the oldest strokes go first, the start of one still being drawn point by point.
    while (sf.points > most_points && !sf.strokes.empty()) {
        auto& oldest = sf.strokes.front();
        const bool drawn = std::any_of(sf.live.begin(), sf.live.end(), [](const auto& l) { return l.second == 0; });
        if (drawn) {
            const size_t n = std::min(sf.points - most_points, oldest.size() - 1);
            oldest.erase(oldest.begin(), oldest.begin() + long(n));
            sf.points -= n;
            break;
        }
        sf.points -= oldest.size();
        sf.strokes.erase(sf.strokes.begin());
        for (auto& [id, index] : sf.live) {
            index--;
        }
    }
    if (used || !fingers.empty()) {
        redraw(Screen::Top);
        if (panel == 0 || grid_mode_) {
            redraw(Screen::Bottom);
        }
        if (!fingers.empty()) {
            wake_in(200); // the still finger's jitter, measured without a report
        }
    }
}

// The square test covers the tabs, so with a square that stays dark only the pad could leave it: after a moment without
// a new square, one that answered turns into Stop.
void HwTest::update_stop(const kit::Input& in) {
    const Surface& low = surf_[0];
    if (stop_shown_ && in.touch.tap() && stop_cell_ == cell_at(in.touch.start_x, in.touch.start_y)) {
        activate(1);
        return;
    }
    if (in.touch.down) {
        return; // it neither comes nor goes under the finger
    }
    const uint32_t quiet = now() - grid_at_;
    int cell = -1;
    double nearest = 1e9;
    for (int i = 0; i < grid_cols * grid_rows; i++) {
        const double d = std::hypot(i % grid_cols - (grid_cols - 1) / 2.0, i / grid_cols - (grid_rows - 1));
        if (low.grid[i] && d < nearest) {
            nearest = d, cell = i;
        }
    }
    const bool show = quiet >= stop_after && cell >= 0;
    if (!show && cell >= 0) {
        wake_in(int(stop_after - quiet) + 1);
    }
    if (show != stop_shown_) {
        stop_shown_ = show;
        stop_cell_ = cell;
        redraw(Screen::Bottom);
    }
}

void HwTest::update_touch(const kit::Input& in) {
    const uint32_t t = now();
    take_touch(0, in.touches, in.fingers, t);
    if (top_touch()) {
        take_touch(1, in.top_touches, in.top_fingers, t);
    }
    if (in.pressed(Button::X)) {
        activate(0);
    }
    if (in.pressed(Button::Y)) {
        activate(1);
    }
    if (grid_mode_ && in.pressed(Button::B)) {
        activate(1);
    }
    if (grid_mode_) {
        update_stop(in);
    } else {
        if (const int id = tapped_control(in); id >= 0) {
            activate(id);
        }
        pad_focus(in);
    }
}

// ---- Screens ----------------------------------------------------------------------------------------------------

void HwTest::update_screens(const kit::Input& in) {
    auto step = [&](int d) {
        pattern_ = (pattern_ + d + pattern_count) % pattern_count;
        pattern_at_ = now();
        sync_ = 0;
        seen_mask_ |= 1u << pattern_;
        patterns_seen_ = std::max(patterns_seen_, __builtin_popcount(seen_mask_));
        haptic(Haptic::Tick);
        redraw();
    };
    if (in.pressed(Button::A) || in.pressed(Button::Right) || in.pressed(Button::Down)) {
        step(1);
    }
    if (in.pressed(Button::B) || in.pressed(Button::Left) || in.pressed(Button::Up)) {
        step(-1);
    }
    if (in.pressed(Button::Y)) {
        target_ = (target_ + 1) % 3;
        pattern_at_ = now();
        haptic(Haptic::Select);
        redraw();
    }
    if (in.pressed(Button::X)) {
        sync_ = (sync_ + 1) % 3;
        sync_at_ = now();
        haptic(Haptic::Select);
        redraw();
    }
    answer_keys(in);
    // A finger held on a pattern that fills the lower panel brings the page back (it covers the tabs and Show on, and a
    // tap steps the pattern: by touch there was no way out).
    if (in.touch.began && !sync_ && target_ != OnTop) {
        held_at_ = std::max(1u, now());
    }
    if (held_at_ && (!in.touch.down || in.touch.moved)) {
        held_at_ = 0;
    } else if (held_at_ && now() - held_at_ >= leave_hold) {
        held_at_ = 0;
        target_ = OnTop, pattern_at_ = now();
        left_by_hold_ = true;
        haptic(Haptic::Hold);
        redraw();
    } else if (held_at_) {
        wake_in(int(leave_hold - (now() - held_at_)) + 1);
    }
    if (left_by_hold_) {
        left_by_hold_ = in.touch.down; // the finger's lift is not a tap on what came up under it
    } else if (in.touch.tap()) {
        for (int i = 0; i < 2 && question() >= 0; i++) {
            if (answer_box(Screens, i).contains(in.touch.x, in.touch.y)) {
                answer(i);
                break;
            }
        }
        if (sync_) {
            sync_ = 0, redraw();
        } else if (target_ != OnTop) {
            step(1); // the bottom shows the pattern: a tap steps on
        } else {
            for (int i = 0; i < pattern_count; i++) {
                if (swatch_box(i).contains(in.touch.x, in.touch.y)) {
                    pattern_ = (i - 1 + pattern_count) % pattern_count, step(1);
                }
            }
            if (swatch_box(pattern_count).contains(in.touch.x, in.touch.y)) {
                sync_ = 1, sync_at_ = now();
                haptic(Haptic::Select);
                redraw();
            }
            for (int i = 0; i < 3; i++) {
                if (target_box(i).contains(in.touch.x, in.touch.y)) {
                    target_ = i, pattern_at_ = now();
                    haptic(Haptic::Select);
                    redraw();
                }
            }
        }
    }
    // The pattern's name shows for a moment, then the panel is all pattern.
    if (!sync_ && now() - pattern_at_ < caption_ms()) {
        // Only the panel the caption fades on.
        if (target_ != OnBottom) {
            redraw(Screen::Top);
        }
        if (target_ != OnTop) {
            redraw(Screen::Bottom);
        }
        animate();
    }
}

// ---- Sound ------------------------------------------------------------------------------------------------------

void HwTest::play(int id) {
    // The kit's mixer (rgds::appkit sound): a mono tone panned hard to a side, or to both.
    kit::Sound pcm;
    double seconds = tone_seconds, pan = 0;
    if (id == sLeft || id == sRight || id == sBoth) {
        pcm = kit::make_tone(1000, seconds);
        pan = id == sLeft ? -1 : id == sRight ? 1 : 0;
    } else if (id == sSweep) {
        pcm = kit::make_tone(sweep_from, seconds = sweep_seconds, .25, sweep_to);
    } else if (id == sPlayBack) {
        if (rec_.empty()) {
            sound_note_ = tr("Record something first");
            haptic(Haptic::Error);
            redraw();
            return;
        }
        // Played back louder: the clip is brought up to half of full scale, so a quiet microphone is still heard.
        float peak = 0;
        for (float v : rec_) {
            peak = std::max(peak, std::abs(v));
        }
        const float gain = peak > 1e-5f ? std::min(200.f, .5f / peak) : 1.f;
        pcm.samples.resize(rec_.size());
        for (size_t i = 0; i < rec_.size(); i++) {
            pcm.samples[i] = std::clamp(rec_[i] * gain, -1.f, 1.f);
        }
        seconds = double(rec_.size()) / kit::audio_rate;
    }
    if (mic_) {
        mic(0);
    }
    stop_sounds(); // a new sound replaces what still plays
    if (!play_sound(pcm, 1, pan)) {
        sound_note_ = fill(tr("No sound output: {0}"), {audio_error()});
        haptic(Haptic::Error);
        redraw();
        return;
    }
    playing_ = id;
    play_at_ = now();
    play_seconds_ = seconds;
    sound_note_ok_ = false;
    // Both sides together is its own bit: it says nothing about each side alone. With headphones in, the tones go to
    // them and say nothing about the speakers.
    read_jack();
    const bool jack = jack_.readable && jack_.plugged;
    asked_ = id == sPlayBack ? cMicrophone : jack ? cHeadphones : cSpeakers;
    (jack ? jack_played_ : played_) |= id == sLeft ? 1 : id == sRight ? 2 : id == sSweep ? 4 : id == sPlayBack ? 8 : 16;
    sound_note_.clear();
    haptic(Haptic::Select);
    save_soon();
    redraw();
}

void HwTest::mic(int mode) {
    if (mode == mic_) {
        mode = 0;
    }
    if (mode && playing_ >= 0) {
        stop_sounds(), playing_ = -1;
    }
    if (!mode) {
        stop_recording();
        mic_ = 0;
        redraw();
        return;
    }
    if (!start_recording()) {
        const std::string error = audio_error();
        sound_note_ = fill(tr("SDL cannot record here: {0}"), {error.empty() ? tr("no microphone") : error});
        haptic(Haptic::Error);
        redraw();
        return;
    }
    mic_ = mode;
    mic_at_ = now();
    asked_ = cMicrophone;
    if (mode == 1) {
        rec_.clear();
    }
    history_.clear();
    peak_hold_db_ = -120;
    sound_note_.clear();
    haptic(Haptic::Select);
    redraw();
}

void HwTest::meter(const std::vector<float>& fresh) {
    for (float v : fresh) {
        wave_.push_back(v);
    }
    if (wave_.size() > 2400) {
        wave_.erase(wave_.begin(), wave_.end() - 2400);
    }
    // The level over the last 50 ms (RMS), in dB of full scale, without its DC: the RG DS's capture is a stereo
    // pair with the microphone on the left and a steady offset on the right, which a mono read averages in, so a
    // dead microphone would read as sound.
    const size_t n = std::min<size_t>(wave_.size(), kit::audio_rate / 20);
    double mean = 0;
    for (size_t i = wave_.size() - n; i < wave_.size(); i++) {
        mean += wave_[i];
    }
    mean = n ? mean / double(n) : 0;
    double sq = 0;
    for (size_t i = wave_.size() - n; i < wave_.size(); i++) {
        sq += (wave_[i] - mean) * (wave_[i] - mean);
    }
    level_db_ = n ? 10 * std::log10(std::max(1e-12, sq / n)) : -120;
    level_db_ = std::max(-120.0, level_db_);
    peak_hold_db_ = std::max(peak_hold_db_ - .5, level_db_);
    if (!fresh.empty()) {
        mic_peak_db_ = std::max(mic_peak_db_, level_db_);
    }
    history_.push_back(float(level_db_));
    if (history_.size() > 240) {
        history_.erase(history_.begin());
    }
}

void HwTest::update_sound(const kit::Input& in) {
    if (const int id = tapped_control(in); id >= 0) {
        focus_on(id), activate(id);
    }
    pad_focus(in);
    answer_keys(in);
    if (in.pressed(Button::B)) {
        if (playing_ >= 0) {
            stop_sounds(), playing_ = -1, redraw();
        }
        if (mic_) {
            mic(0);
        }
    }
    const uint32_t t = now();
    if (playing_ >= 0 && t - play_at_ >= uint32_t(play_seconds_ * 1000) + 150) {
        stop_sounds(); // the kit lets go of the stream soon after, so the speaker amplifier can switch off again
        playing_ = -1;
        redraw();
    }
    if (audio_open() != audio_was_open_) {
        audio_was_open_ = !audio_was_open_, redraw(); // "Sound is free again"
    }
    // The device opens on the kit's worker: one that could not be opened ends the sound and says why.
    if (playing_ >= 0 && !audio_open() && !sounds_playing() && !audio_error().empty() && t - play_at_ > 100) {
        sound_note_ = fill(tr("No sound output: {0}"), {audio_error()});
        playing_ = -1;
        haptic(Haptic::Error);
        redraw();
    }
    // Listening stops by itself after half a minute (the microphone and a 60 Hz meter otherwise stay on).
    if (mic_ == 2 && t - mic_at_ >= 30000) {
        mic(0);
        sound_note_ = tr("Listening stopped after 30 s");
        sound_note_ok_ = true;
    }
    if (t - jack_read_at_ >= 1000 || !jack_read_at_) {
        jack_read_at_ = t ? t : 1;
        read_jack();
    }
    wake_in(1000); // the jack, read once a second
    if (mic_) {
        std::vector<float> fresh = take_recording();
        if (mic_ == 1) {
            const size_t room = size_t(record_seconds * kit::audio_rate) -
                                std::min(rec_.size(), size_t(record_seconds * kit::audio_rate));
            rec_.insert(rec_.end(), fresh.begin(), fresh.begin() + long(std::min(room, fresh.size())));
            if (t - mic_at_ >= uint32_t(record_seconds * 1000)) {
                // Padded with silence when the device gave less than asked (a test, a stalled driver).
                rec_.resize(size_t(record_seconds * kit::audio_rate), 0.f);
                mic(0);
                // The clip drops from the waveform onto Play back.
                kit::Flight f;
                f.from_screen = Screen::Top;
                f.from = {24, 360, 592, 56};
                f.to_screen = Screen::Bottom;
                f.to = sound_box(sPlayBack);
                f.seconds = .5;
                f.arc = 30;
                f.draw = [this](Canvas& c, const Box& at, double tt) {
                    chip_flight(c, at, tr("Recording"), tt);
                };
                f.landed = [this] {
                    focus_on(sPlayBack);
                    haptic(Haptic::Tick);
                    redraw();
                };
                fly(f);
            }
        }
        meter(fresh);
    }
}

// ---- Rumble -----------------------------------------------------------------------------------------------------

std::vector<std::array<double, 3>> HwTest::pulses(int i) const {
    // As rgds::Haptics::play scales them (src/platform/haptics.hpp).
    std::vector<std::array<double, 3>> out;
    const auto& p = rgds::haptic_patterns[size_t(i)];
    const double s = strength_steps[strength_] / 100.0;
    int at = 0;
    for (int k = 0; k < p.count; k++) {
        const auto& pulse = p.pulses[size_t(k)];
        at += pulse.gap;
        const int ms = std::max(8, int(std::lround(pulse.ms * (.6 + 1.6 * s))));
        out.push_back({double(at), double(ms), std::clamp(pulse.drive * (.4 + .9 * s), 0.0, 1.0)});
        at += ms;
    }
    return out;
}

void HwTest::play_haptic(int i) {
    motor_.set_strength(strength_steps[strength_]);
    motor_.play(rgds::Haptic(i), true);
    level_ = -1;
    haptic_ = i;
    haptic_at_ = now();
    haptics_played_++;
    save_soon();
    // Its name rises to the timeline above as it plays.
    kit::Flight f;
    f.from_screen = Screen::Bottom;
    f.from = haptic_box(i);
    f.to_screen = Screen::Top;
    f.to = {24, 62, 300, 44};
    f.seconds = .34;
    f.arc = -24;
    const std::string label = tr(haptic_name(i));
    f.draw = [this, label](Canvas& c, const Box& at, double t) {
        chip_flight(c, at, label, t);
    };
    fly(f);
    redraw();
}

void HwTest::update_rumble(const kit::Input& in) {
    if (const int id = tapped_control(in); id >= 0) {
        focus_on(id), activate(id);
    }
    pad_focus(in);
    answer_keys(in);
    if (in.pressed(Button::B)) {
        motor_.stop(), haptic_ = level_ = -1, redraw();
    }
    const uint32_t t = now();
    if (haptic_ >= 0) {
        const auto ps = pulses(haptic_);
        const double end = ps.empty() ? 0 : ps.back()[0] + ps.back()[1];
        if (t - haptic_at_ > uint32_t(std::max(400.0, end + 250))) {
            haptic_ = -1, redraw();
        }
    }
    if (level_ >= 0 && t - haptic_at_ > 700) {
        level_ = -1, redraw();
    }
    // Once quiet, one more step a little later lets the motor's device go (Haptics::poll closes it after 4 s).
    if (haptic_ < 0 && level_ < 0 && motor_.open_now() && !release_due_) {
        release_due_ = true, wake_in(4500);
    }
    if (!motor_.open_now()) {
        release_due_ = false;
    }
}

// ---- Battery ----------------------------------------------------------------------------------------------------

void HwTest::sample_power() {
    supplies_ = hw::read_supplies();
    lid_ = hw::read_lid();
    for (const auto& s : supplies_) {
        if (s.battery()) {
            samples_.push_back({(now() - battery_since_) / 1000.0, s.capacity, s.amps, s.volts, s.celsius});
            if (samples_.size() > 900) {
                samples_.erase(samples_.begin());
            }
            break;
        }
    }
}

void HwTest::update_battery(const kit::Input& in) {
    if (const int id = tapped_control(in); id >= 0) {
        focus_on(id), activate(id);
    }
    pad_focus(in);
    const uint32_t t = now();
    if (!sampled_ || t - sampled_at_ >= 1000) {
        if (!sampled_) {
            samples_.clear();
        }
        sampled_ = true;
        sampled_at_ = t;
        sample_power();
        redraw();
    }
    // Once a second, and nothing in between.
    wake_in(int(1000 - std::min<uint32_t>(1000, t - sampled_at_)));
}

// ---- Report -----------------------------------------------------------------------------------------------------

void HwTest::update_report(const kit::Input& in) {
    if (const int id = tapped_control(in); id >= 0) {
        focus_on(id);
        activate(id);
    }
    pad_focus(in);
    if (in.pressed(Button::Start)) {
        activate(10);
    }
    if (confirm_until_ && int32_t(confirm_until_ - now()) <= 0) {
        confirm_until_ = 0, redraw(Screen::Bottom);
    }
    // The report on the upper panel scrolls: Y or More a page on, or a finger on the upper panel's touchscreen (the Plus
    // has none).
    if (in.pressed(Button::Y)) {
        scroll_report();
    }
    int scroll = report_scroll_;
    if (in.top_touch.down && in.top_touch.moved) {
        const int most = std::max(0, report_lines() - report_rows());
        if (in.top_touch.began || report_drag_from_ < 0) {
            report_drag_from_ = report_scroll_;
        }
        scroll = std::clamp(report_drag_from_ - (in.top_touch.y - in.top_touch.start_y) / 19, 0, most);
    }
    if (!in.top_touch.down) {
        report_drag_from_ = -1;
    }
    if (scroll != report_scroll_) {
        report_scroll_ = scroll;
        redraw();
    }
}

// A page of the report on, back to the top after the end.
void HwTest::scroll_report() {
    const int most = std::max(0, report_lines() - report_rows());
    report_scroll_ = report_scroll_ >= most ? 0 : std::min(most, report_scroll_ + report_rows() - 2);
    haptic(Haptic::Tick);
    redraw();
}

void HwTest::activate(int id) {
    if (id >= answer_ids) {
        answer(id - answer_ids);
        return;
    }
    switch (page_) {
    case Touch:
        if (id == 0) {
            for (auto& sf : surf_) {
                sf.strokes.clear();
                sf.live.clear();
                sf.history.clear();
                sf.heat.fill(0);
                sf.points = 0;
            }
            haptic(Haptic::Back);
        } else {
            grid_mode_ = !grid_mode_;
            grid_at_ = now();
            stop_shown_ = false;
            // A new square test starts over once every panel was done; a panel still to do keeps what is done.
            if (grid_mode_ && touch_done()) {
                for (auto& sf : surf_) {
                    for (bool& b : sf.grid) {
                        b = false;
                    }
                    sf.grid_done = false;
                }
            }
            haptic(Haptic::Select);
        }
        save_soon();
        redraw();
        break;
    case Sound:
        if (id == sRecord) {
            mic(1);
        } else if (id == sListen) {
            mic(2);
        } else {
            play(id);
        }
        break;
    case Rumble:
        if (id >= 100 && id < 104) {
            strength_ = id - 100;
            haptic(Haptic::Select);
            if (haptic_ >= 0) {
                play_haptic(haptic_);
            }
            save_soon();
        } else if (id >= 200) {
            level_ = id - 200;
            haptic_ = -1;
            haptic_at_ = now();
            motor_.set_rumble_strength(100);
            motor_.rumble(rumble_levels[level_] / 100.f, 600);
            haptics_played_++;
        } else {
            play_haptic(id);
        }
        redraw();
        break;
    case Battery:
        series_ = id;
        haptic(Haptic::Tick);
        redraw();
        break;
    case Report:
        report_.clear();
        if (id < check_count) {
            // Round the verdicts: automatic -> Works -> Problem -> Not checked -> automatic again (2026-12-01: once
            // changed by hand it could never go back), skipping one that would show the same as now.
            static const int order[] = {-1, 1, 2, 0};
            const int shown = verdict(id);
            int at = 0;
            while (at < 4 && order[at] != manual_[id]) {
                at++;
            }
            for (int k = 1; k <= 4; k++) {
                const int next = order[(at + k) % 4];
                manual_[id] = next;
                if (verdict(id) != shown || next == -1) {
                    break;
                }
            }
            haptic(Haptic::Tick);
            save_soon();
            redraw();
        } else if (id == 10) {
            save_report();
        } else if (id == 12) {
            scroll_report();
        } else if (int32_t(confirm_until_ - now()) > 0) {
            confirm_until_ = 0;
            start_over();
        } else {
            // Start over clears every result: a second press within three seconds does it.
            confirm_until_ = now() + 3000;
            haptic(Haptic::Hold);
            wake_in(3100);
            redraw(Screen::Bottom);
        }
        break;
    default:
        break;
    }
}

int HwTest::verdict(int i) const {
    if (manual_[i] >= 0) {
        return manual_[i];
    }
    if (i == cButtons && checklist_done()) {
        return drifting() >= 0 ? 2 : sticks_rest() ? 1 : 0;
    }
    if (i == cTouch && touch_done()) {
        return 1;
    }
    // Headphones: the switch alone (seen in and out) says nothing about the sound, so they are asked about.
    if (i == cBattery) {
        for (const auto& s : supplies_) {
            if (s.battery() && !std::isnan(s.capacity) && !std::isnan(s.volts)) {
                return 1;
            }
        }
    }
    return 0;
}

std::string HwTest::detail(int i, bool translated) const {
    // English templates; on screen in the owner's language, in report.txt as they are.
    auto w = [&](const char* english, const std::vector<std::string>& with = {}) {
        return fill(translated ? tr(english) : std::string(english), with);
    };
    auto squares = [](const Surface& sf) {
        int cells = 0;
        for (bool b : sf.grid) {
            cells += b;
        }
        return cells;
    };
    auto played = [&](int bits) {
        std::string s;
        for (const auto& [bit, name] :
             {std::pair<int, const char*>{1, "left"}, {2, "right"}, {16, "both"}, {4, "sweep"}}) {
            if (bits & bit) {
                s += (s.empty() ? "" : ", ") + w(name);
            }
        }
        return s.empty() ? s : w("Played {0}", {s});
    };
    switch (i) {
    case cButtons: {
        std::string s = w("{0} of {1} ticked", {std::to_string(ticked_count()), std::to_string(required_count())});
        if (sticks_[0].range >= 0) {
            s += ", " + w("stick reach {0}", {percent(sticks_[0].range)});
        }
        if (sticks_[1].range >= 0) {
            s += ", " + w("right stick reach {0}", {percent(sticks_[1].range)});
        }
        if (const int k = drifting(); k >= 0) {
            s = w("A stick does not rest in the middle") + ": " + percent(sticks_[k].rest);
        } else if (checklist_done() && !sticks_rest()) {
            s = w("Let go of the sticks for a moment");
        }
        return s;
    }
    case cTouch: {
        const std::string all = std::to_string(grid_cols * grid_rows);
        std::string s = w("{0} of {1} squares", {std::to_string(squares(surf_[0])), all});
        if (top_touch()) {
            s += ", " + w("top {0} of {1}", {std::to_string(squares(surf_[1])), all});
        }
        if (surf_[0].best_rate > 0) {
            s += ", " + w("{0} reports/s", {std::to_string(int(surf_[0].best_rate))});
        }
        return s;
    }
    case cScreens:
        return w("{0} of {1} patterns shown", {std::to_string(patterns_seen_), std::to_string(pattern_count)});
    case cSpeakers: {
        const std::string s = played(played_);
        return s.empty() ? w("Nothing played yet") : s;
    }
    case cMicrophone:
        if (mic_peak_db_ < -150) {
            return w("Not listened to yet");
        }
        return w("Loudest {0} dB", {std::to_string(int(std::lround(mic_peak_db_)))}) + ", " +
               w(mic_peak_db_ > -50 ? "heard sound" : "nearly silent");
    case cRumble:
        return haptics_played_ ? w("{0} played", {std::to_string(haptics_played_)}) : w("Nothing played yet");
    case cHeadphones:
        if (const std::string s = played(jack_played_); !s.empty()) {
            return s;
        }
        if (jack_.path.empty() && !jack_seen_) {
            return w("No jack switch found");
        }
        if (jack_seen_ == 3) {
            return w("Plugged in and out");
        }
        if (jack_seen_ == 1) {
            return w("Seen plugged in, not out yet");
        }
        if (jack_seen_ == 2) {
            return w("Plug headphones in once");
        }
        return w("Not tried yet");
    case cBattery:
        for (const auto& s : supplies_) {
            if (s.battery()) {
                return std::isnan(s.capacity) ? w("Battery found, no charge reading")
                                              : w("{0}% charged", {std::to_string(int(s.capacity))});
            }
        }
        return supplies_.empty() ? w("Open the Battery page") : w("No battery among the power supplies");
    default:
        return {};
    }
}

std::string HwTest::report_text() const {
    std::ostringstream r;
    char when[64];
    const std::time_t now_t = std::time(nullptr);
    std::strftime(when, sizeof(when), "%Y-%m-%d %H:%M %Z", std::localtime(&now_t));
    const std::string model = hw::device_model();
    const char* core = std::getenv("RGDS_CORE_VERSION");
    r << "RG DS Core hardware test " << version << "\n";
    r << "Device: " << (model.empty() ? "unknown (no /proc/device-tree/model: not on the handheld)" : model) << "\n";
    r << "Date: " << when << "\n";
    r << "System: " << hw::kernel() << (core && *core ? std::string(", RG DS Core ") + core : std::string()) << "\n";
    r << "\n";
    for (int i = 0; i < check_count; i++) {
        r << check_names[i] << ": " << verdict_names[verdict(i)] << " (" << detail(i) << ")\n";
    }
    r << "\nButtons\n";
    std::string missing;
    for (int i = 0; i < item_count; i++) {
        if (required(i) && !ticked_[i]) {
            missing += std::string(missing.empty() ? "" : ", ") + item_names[i];
        }
    }
    r << "  checklist: " << ticked_count() << " of " << required_count()
      << (missing.empty() ? " (all)" : " (not pressed: " + missing + ")") << "\n";
    if (!has_pad_) {
        r << (single_stick_ ? "  L2, R2, L3 and the stick" : "  L2, R2, L3, R3 and the sticks")
          << " need the handheld's pad (none found)\n";
    }
    for (int k = 0; k < 2; k++) {
        if (single_stick_ && k) {
            continue;
        }
        const Stick& st = sticks_[k];
        if (st.range >= 0) {
            r << (k ? "  right stick: reach " : "  stick: reach ") << percent(st.range) << ", roundness error "
              << percent(st.round) << (st.rest >= 0 ? ", rests " + percent(st.rest) + " off centre" : "") << "\n";
        }
    }
    {
        std::string sys;
        if (keys_.home) {
            sys += " Home";
        }
        if (keys_.power) {
            sys += " Power";
        }
        if (keys_.volume_up) {
            sys += " Volume+";
        }
        if (keys_.volume_down) {
            sys += " Volume-";
        }
        r << "  system keys seen:" << (sys.empty() ? " none (Home, power and volume belong to the system)" : sys)
          << "\n";
    }
    r << "\nTouch\n";
    for (int k = 0; k < (top_touch() ? 2 : 1); k++) {
        const Surface& sf = surf_[k];
        int cells = 0, heat_cells = 0;
        for (bool b : sf.grid) {
            cells += b;
        }
        for (int v : sf.heat) {
            heat_cells += v > 0;
        }
        const char* name = k ? "  top screen" : "  lower screen";
        r << name << ": squares " << cells << " of " << grid_cols * grid_rows << ", drawn over "
          << percent(heat_cells / double(sf.heat.size())) << "\n";
        r << "    fastest rate: " << int(sf.best_rate)
          << " reports/s (one moving finger), most fingers at once: " << sf.max_fingers << "\n";
        if (sf.jitter >= 0) {
            r << "    held finger jitter: " << fixed(sf.jitter, 2) << " px (RMS)\n";
        }
    }
    if (!top_touch()) {
        r << "  top screen: no touchscreen on this model\n";
    }
    r << "\nSound\n";
    r << "  " << detail(cSpeakers) << "\n";
    r << "  microphone: " << detail(cMicrophone) << "\n";
    if (jack_.path.empty()) {
        r << "  headphone jack: no switch found\n";
    } else {
        r << "  headphone jack: " << detail(cHeadphones) << (jack_.plugged ? " (plugged in now)" : "") << "\n";
    }
    r << "\nBattery and lid\n";
    const auto supplies = hw::read_supplies();
    if (supplies.empty()) {
        r << "  no power supplies under " << hw::power_root() << "\n";
    }
    for (const auto& s : supplies) {
        r << "  " << s.name << " (" << (s.type.empty() ? "?" : s.type) << ")";
        if (!s.status.empty()) {
            r << " " << s.status;
        }
        if (s.online >= 0) {
            r << (s.online ? " online" : " offline");
        }
        if (!std::isnan(s.capacity)) {
            r << ", " << int(s.capacity) << "%";
        }
        if (!std::isnan(s.volts)) {
            r << ", " << fixed(s.volts, 3) << " V";
        }
        if (!std::isnan(s.amps)) {
            r << ", " << int(std::lround(s.amps * 1000)) << " mA";
        }
        if (!std::isnan(s.celsius)) {
            r << ", " << fixed(s.celsius, 1) << " C";
        }
        r << "\n";
    }
    const hw::Lid lid = hw::read_lid();
    if (lid.path.empty() || !lid.readable) {
        r << "  lid: not tested here (closing it puts the handheld to sleep; the system handles it)\n";
    } else {
        r << "  lid: " << (lid.closed ? "closed" : "open") << " (" << lid.path << ")\n";
    }
    return r.str();
}

bool HwTest::write_report() const {
    // As the kit writes state.ini: flushed to the card before it replaces the last one (the data partition is exFAT).
    return kit::write_durably((std::filesystem::path(data_dir()) / "report.txt").string(), report_text());
}

void HwTest::save_report() {
    if (!write_report()) {
        toast(tr("Could not save the report"), 3);
        haptic(Haptic::Error);
        return;
    }
    saved_path_ = (std::filesystem::path(data_dir()) / "report.txt").string();
    haptic(Haptic::Select);
    kit::Flight f;
    f.from_screen = Screen::Bottom;
    f.from = save_box();
    f.to_screen = Screen::Top;
    f.to = {24, 52, 592, 44};
    f.seconds = .45;
    f.arc = -30;
    f.draw = [this](Canvas& c, const Box& at, double t) {
        chip_flight(c, at, "report.txt", t);
    };
    f.landed = [this] {
        toast(tr("Report saved"), 1);
        redraw();
    };
    fly(f);
    redraw();
}

void HwTest::start_over() {
    for (int i = 0; i < item_count; i++) {
        ticked_[i] = false;
    }
    stamped_ = false;
    log_.clear();
    any_press_ = false;
    for (auto& st : sticks_) {
        st = Stick{};
    }
    for (auto& sf : surf_) {
        sf = Surface{};
    }
    patterns_seen_ = 0;
    seen_mask_ = 0;
    played_ = jack_played_ = 0;
    asked_ = -1;
    report_scroll_ = 0;
    mic_peak_db_ = -200;
    rec_.clear();
    haptics_played_ = 0;
    jack_seen_ = 0;
    for (int& m : manual_) {
        m = -1;
    }
    saved_path_.clear();
    keys_ = SystemKeys{};
    haptic(Haptic::Back);
    toast(tr("Starting over"), 0);
    save_soon();
    redraw();
}

// ---------------------------------------------------------------------------------------------------------------
// Drawing: shared pieces.

void HwTest::header(Canvas& c, const std::string& right, bool right_accent) const {
    const auto& l = look();
    kit::text(c, font(), 24, font().centred(24, 28), tr(page_titles[page_]), 24, l.ink);
    if (!right.empty()) {
        const int w = font().measure(right, 16) + 24;
        play::chip(c, l, font(), 616 - w, 28, right, right_accent);
    }
}

void HwTest::hints(Canvas& c, const std::vector<kit::Hint>& hs) const {
    kit::key_hints(c, look(), font(), 320, 462, hs, 0, 16);
}

void HwTest::tabs(Canvas& c) const {
    const auto& l = look();
    const Box t = tab_track();
    play::sunken(c, l, t, t.h / 2);
    const double w = double(t.w) / page_count;
    const int px = t.x + 3 + int(std::lround(tab_ * w));
    play::raised(c, l, px, t.y + 3, int(w) - 6, t.h - 6, (t.h - 6) / 2, l.accent, 0, false);
    for (int i = 0; i < page_count; i++) {
        const Box b = tab_box(i);
        const double lit = 1 - std::min(1.0, std::abs(tab_ - i));
        const Rgb ink = play::mix(l.muted, l.on_accent, int(lit * 256));
        const std::string name = font().fit(tr(tab_names[i]), 16, b.w - 4);
        kit::text(c, font(), b.x + b.w / 2, font().centred(16, b.y + b.h / 2), name, 16, ink, 0);
    }
}

void HwTest::ring_focus(Canvas& c, const Box& b, int r) const {
    const auto& l = look();
    c.rounded_rect(b.x - 4, b.y - 4, b.w + 8, b.h + 8, r + 4, l.accent);
    c.rounded_rect(b.x - 2, b.y - 2, b.w + 4, b.h + 4, r + 2, l.background);
}

void HwTest::tile(Canvas& c, const Box& b, const std::string& label, bool lit, bool focus, const std::string& sub,
                  double press, int size) const {
    const auto& l = look();
    while (size > 16 && font().measure(label, size) > b.w - 16) {
        size -= 4; // a longer language: smaller before it is cut
    }
    const Rgb fill = lit ? l.accent : play::mix(l.panel, l.line, l.dark ? 110 : 60);
    if (focus) {
        ring_focus(c, b, 14);
    }
    play::raised(c, l, b.x, b.y, b.w, b.h, 14, fill, press);
    const Rgb ink = lit ? l.on_accent : play::Look::ink_on(fill);
    const int dy = int(std::lround(2 * press));
    if (sub.empty()) {
        const std::string s = font().fit(label, size, b.w - 16);
        kit::text(c, font(), b.x + b.w / 2, font().centred(size, b.y + b.h / 2) + dy, s, size, ink, 0);
    } else {
        const std::string s = font().fit(label, size, b.w - 16);
        const std::string t = font().fit(sub, 16, b.w - 16);
        kit::text(c, font(), b.x + b.w / 2, font().centred(size, b.y + b.h / 2 - 11) + dy, s, size, ink, 0);
        kit::text(c, font(), b.x + b.w / 2, font().centred(16, b.y + b.h / 2 + 15) + dy, t, 16,
                  lit ? l.on_accent : l.muted, 0, lit ? 200 : 255);
    }
}

void HwTest::note(Canvas& c, const Box& b, const std::string& title, const std::string& body) const {
    const auto& l = look();
    play::card(c, l, b);
    kit::text(c, font(), b.x + b.w / 2, font().centred(24, b.y + b.h / 2 - (body.empty() ? 0 : 16)), title, 24, l.ink,
              0);
    if (!body.empty()) {
        const auto lines = two_lines(font(), body, 20, b.w - 40);
        for (size_t i = 0; i < lines.size(); i++) {
            kit::text(c, font(), b.x + b.w / 2, font().centred(20, b.y + b.h / 2 + 18 + 26 * int(i)), lines[i], 20,
                      l.muted, 0);
        }
    }
}

// "Did it work?" with Yes and No, once the page has shown, played or shaken enough to tell.
void HwTest::draw_question(Canvas& c) const {
    const int check = question();
    if (check < 0) {
        return;
    }
    const auto& l = look();
    const Box yes = answer_box(page_, 0);
    const int cy = yes.y + yes.h / 2, room = yes.x - 24 - 12;
    kit::text(c, font(), 24, font().centred(16, cy - 12), tr(check_names[check]), 16, l.muted);
    const std::string ask = tr("Did it work?");
    const int size = font().measure(ask, 20) <= room ? 20 : 16;
    kit::text(c, font(), 24, font().centred(size, cy + 11), font().fit(ask, size, room), size, l.ink);
    for (int i = 0; i < 2; i++) {
        const Box b = answer_box(page_, i);
        const bool on = manual_[check] == (i ? 2 : 1);
        const Rgb fill = on ? (i ? bad : good) : play::mix(l.panel, l.line, l.dark ? 110 : 60);
        if (focused(answer_ids + i)) {
            ring_focus(c, b, 14);
        }
        play::raised(c, l, b.x, b.y, b.w, b.h, 14, fill, on ? .6 : 0);
        const char* key = i ? "SELECT" : "START";
        const int kw = std::max(24, font().measure(key, 16) + 14);
        const std::string word = font().fit(tr(i ? "No" : "Yes"), 20, b.w - kw - 20);
        const int x = b.x + (b.w - kw - 8 - font().measure(word, 20)) / 2;
        kit::key_badge(c, l, font(), x, cy, key);
        kit::text(c, font(), x + kw + 8, font().centred(20, cy), word, 20,
                  on ? Rgb{255, 255, 255} : play::Look::ink_on(fill));
    }
}

void HwTest::draw_stamp(Canvas& c, const Box& at, int alpha) const {
    const auto& l = look();
    const int r = std::min(at.h / 2, 16);
    play::soft_round(c, at.x, at.y + 4, at.w, at.h, r, l.shadow(), alpha * (l.dark ? 80 : 30) / 255);
    c.rounded_rect(at.x, at.y, at.w, at.h, r, good, alpha);
    c.rounded_rect(at.x + 3, at.y + 3, at.w - 6, at.h - 6, std::max(2, r - 3), l.panel, alpha);
    const int size = at.h >= 50 ? 24 : 20;
    const std::string s = tr("All buttons work");
    const int tw = font().measure(s, size), total = tw + 30;
    const int x0 = at.x + (at.w - total) / 2, cy = at.y + at.h / 2;
    play::disc(c, x0 + 10, cy, 12, good, alpha);
    play::icon(c, l, play::Icon::Check, x0 + 10, cy, 14, Rgb{255, 255, 255}, alpha);
    kit::text(c, font(), x0 + 30, font().centred(size, cy), s, size, good, -1, alpha);
}

void HwTest::chip_flight(Canvas& c, const Box& at, const std::string& label, double t) const {
    const auto& l = look();
    const int h = std::min(at.h, 48), y = at.y + (at.h - h) / 2;
    const int size = h >= 40 ? 24 : 20;
    const int w = std::min(at.w, font().measure(label, size) + 40), x = at.x + (at.w - w) / 2;
    play::soft_round(c, x, y + 4, w, h, h / 2, l.shadow(), l.dark ? 90 : 40);
    play::glossy(c, x, y, w, h, h / 2, l.accent);
    kit::text(c, font(), x + w / 2, font().centred(size, y + h / 2), font().fit(label, size, w - 16), size, l.on_accent,
              0, int(255 * std::min(1.0, .4 + t * 3)));
}

void HwTest::draw_top(Canvas& c) {
    c.fill(look().background);
    switch (page_) {
    case Buttons:
        top_buttons(c);
        break;
    case Touch:
        top_touch(c);
        break;
    case Screens:
        top_screens(c);
        break;
    case Sound:
        top_sound(c);
        break;
    case Rumble:
        top_rumble(c);
        break;
    case Battery:
        top_battery(c);
        break;
    case Report:
        top_report(c);
        break;
    default:
        break;
    }
}

void HwTest::draw_bottom(Canvas& c) {
    play::backdrop(c, look());
    switch (page_) {
    case Buttons:
        bottom_buttons(c);
        break;
    case Touch:
        bottom_touch(c);
        break;
    case Screens:
        bottom_screens(c);
        break;
    case Sound:
        bottom_sound(c);
        break;
    case Rumble:
        bottom_rumble(c);
        break;
    case Battery:
        bottom_battery(c);
        break;
    case Report:
        bottom_report(c);
        break;
    default:
        break;
    }
    const bool tabs_shown = !(page_ == Touch && grid_mode_) && !(page_ == Screens && (sync_ || target_ != OnTop));
    if (tabs_shown) {
        tabs(c);
    }
}

// ---- Buttons ----------------------------------------------------------------------------------------------------

void HwTest::draw_device(Canvas& c, const Box& d) const {
    const auto& l = look();
    play::card(c, l, d, false, 22);
    auto fill_for = [&](int i) {
        if (down_[i]) {
            return l.accent;
        }
        if (ticked_[i]) {
            return play::mix(l.panel, good, l.dark ? 120 : 90);
        }
        if (!required(i)) {
            return play::mix(l.panel, l.background, 128);
        }
        return play::mix(l.panel, l.line, l.dark ? 150 : 90);
    };
    auto ink_for = [&](int i) {
        if (down_[i]) {
            return l.on_accent;
        }
        if (!required(i)) {
            return l.muted;
        }
        return play::Look::ink_on(fill_for(i));
    };
    auto glow = [&](int i, int x, int y, int w, int h, int r) {
        if (hold_flash_[i] > 0.01) {
            c.rounded_rect(x - 5, y - 5, w + 10, h + 10, r + 5, l.accent, int(90 * hold_flash_[i]));
        }
    };
    auto pill = [&](int i, int x, int y, int w, int h, const char* label, int size = 16) {
        glow(i, x, y, w, h, h / 2);
        play::raised(c, l, x, y, w, h, h / 2, fill_for(i), down_[i] ? 1 : 0, false);
        kit::text(c, font(), x + w / 2, font().centred(size, y + h / 2), label, size, ink_for(i), 0);
    };
    // Shoulders along the top edge: L2 outside L, R2 outside R.
    pill(iL2, d.x + 18, d.y + 14, 64, 28, "L2");
    pill(iL, d.x + 90, d.y + 14, 64, 28, "L");
    pill(iR, d.x + d.w - 154, d.y + 14, 64, 28, "R");
    pill(iR2, d.x + d.w - 82, d.y + 14, 64, 28, "R2");
    // The sticks: each knob follows its stick; L3/R3 light the ring. The left one above the D-pad, the right one
    // below the face buttons.
    auto stick = [&](int scx, int scy, int click, int item, const Stick& st) {
        glow(click, scx - 36, scy - 36, 72, 72, 36);
        play::disc(c, scx, scy, 36, down_[click] ? l.accent : play::mix(l.panel, l.line, l.dark ? 120 : 70));
        play::disc(c, scx, scy, 30, l.panel);
        const int kx = scx + int(std::lround(st.x * 14)), ky = scy + int(std::lround(st.y * 14));
        play::disc(c, kx, ky + 2, 21, l.shadow(), l.dark ? 90 : 40);
        play::disc(c, kx, ky, 21, ticked_[item] ? play::mix(l.panel, good, l.dark ? 140 : 110) : fill_for(item));
        play::disc(c, kx, ky, 13, play::mix(fill_for(item), l.background, 40));
    };
    stick(d.x + 92, d.y + 104, iL3, iStick, sticks_[0]);
    if (!single_stick_) {
        stick(d.x + d.w - 92, d.y + 238, iR3, iRStick, sticks_[1]);
    }
    // The D-pad below the left stick.
    const int dcx = d.x + 92, dcy = d.y + 214, arm = 30, thick = 30;
    const Rgb base = play::mix(l.panel, l.line, l.dark ? 150 : 90);
    c.rounded_rect(dcx - thick / 2, dcy - arm - thick / 2, thick, 2 * arm + thick, 8, base);
    c.rounded_rect(dcx - arm - thick / 2, dcy - thick / 2, 2 * arm + thick, thick, 8, base);

    const struct {
        int item, x, y;
    } arms[] = {{iUp, 0, -1}, {iDown, 0, 1}, {iLeft, -1, 0}, {iRight, 1, 0}};

    for (const auto& a : arms) {
        const int x = dcx + a.x * arm - thick / 2 + 3, y = dcy + a.y * arm - thick / 2 + 3;
        glow(a.item, x, y, thick - 6, thick - 6, 6);
        c.rounded_rect(x, y, thick - 6, thick - 6, 6, fill_for(a.item));
        // A small arrow.
        const double ax = dcx + a.x * arm, ay = dcy + a.y * arm, s = 6;
        const Rgb ink = ink_for(a.item);
        if (a.x == 0) {
            kit::line(c, ax - s, ay - a.y * s / 2, ax, ay + a.y * s / 2, 2.2, ink);
            kit::line(c, ax + s, ay - a.y * s / 2, ax, ay + a.y * s / 2, 2.2, ink);
        } else {
            kit::line(c, ax - a.x * s / 2, ay - s, ax + a.x * s / 2, ay, 2.2, ink);
            kit::line(c, ax - a.x * s / 2, ay + s, ax + a.x * s / 2, ay, 2.2, ink);
        }
    }
    // A B X Y as the DS has them: X top, A right, B bottom, Y left.
    const int bcx = d.x + d.w - 92, bcy = d.y + 110, sp = 38;

    const struct {
        int item, x, y;
        const char* name;
    } face[] = {{iX, 0, -1, "X"}, {iA, 1, 0, "A"}, {iB, 0, 1, "B"}, {iY, -1, 0, "Y"}};

    for (const auto& f : face) {
        const int x = bcx + f.x * sp, y = bcy + f.y * sp;
        if (hold_flash_[f.item] > 0.01) {
            play::disc(c, x, y, 28, l.accent, int(90 * hold_flash_[f.item]));
        }
        play::disc(c, x, y + 2, 22, l.shadow(), l.dark ? 90 : 40);
        play::disc(c, x, y + (down_[f.item] ? 2 : 0), 22, fill_for(f.item));
        kit::text(c, font(), x, font().centred(20, y + (down_[f.item] ? 2 : 0)), f.name, 20, ink_for(f.item), 0);
    }
    // SELECT and START in the middle.
    pill(iSelect, d.x + d.w / 2 - 38, d.y + 176, 76, 26, "SELECT");
    pill(iStart, d.x + d.w / 2 - 38, d.y + 210, 76, 26, "START");
}

void HwTest::draw_stick(Canvas& c, int cx, int cy, int r) const {
    const auto& l = look();
    play::disc(c, cx, cy, r + 10, l.panel);
    // The gate: a full circle, and the kit's D-pad threshold (the stick moves lists past half way).
    for (int k = 0; k < 96; k++) {
        const double a0 = k * 2 * M_PI / 96, a1 = (k + 1) * 2 * M_PI / 96;
        kit::line(c, cx + r * std::cos(a0), cy + r * std::sin(a0), cx + r * std::cos(a1), cy + r * std::sin(a1), 1.4,
                  l.line);
        if (k % 2 == 0) {
            const double t = .49 * r;
            kit::line(c, cx + t * std::cos(a0), cy + t * std::sin(a0), cx + t * std::cos(a1), cy + t * std::sin(a1),
                      1.2, l.muted, 140);
        }
    }
    c.fill_rect(cx - r, cy, 2 * r, 1, l.line, 120);
    c.fill_rect(cx, cy - r, 1, 2 * r, l.line, 120);
    if (!has_pad_) {
        kit::text(c, font(), cx, font().centred(16, cy - 10), tr("No stick on"), 16, l.muted, 0);
        kit::text(c, font(), cx, font().centred(16, cy + 10), tr("this computer"), 16, l.muted, 0);
        return;
    }
    // Both sticks in the one gate (the left in the accent, the right in green), the one moved last on top: where
    // each has reached all the way round, a short trail and the stick itself.
    for (int pass = 0; pass < 2; pass++) {
        const int k = pass == 0 ? 1 - last_stick_ : last_stick_;
        if (single_stick_ && k) {
            continue;
        }
        const Stick& st = sticks_[k];
        const Rgb ink = k ? good : l.accent;
        std::vector<double> xs, ys;
        for (int i = 0; i <= stick_bins; i++) {
            const int b = i % stick_bins;
            const double a = (b + .5) / stick_bins * 2 * M_PI - M_PI, rr = st.reach[size_t(b)];
            xs.push_back(rr > 0 ? cx + rr * r * std::cos(a) : NAN);
            ys.push_back(rr > 0 ? cy + rr * r * std::sin(a) : NAN);
        }
        kit::polyline(c, xs, ys, 2.4, ink, k == last_stick_ ? 255 : 150);
        for (size_t i = 1; i < st.trail.size(); i++) {
            kit::line(c, cx + st.trail[i - 1].x * r, cy + st.trail[i - 1].y * r, cx + st.trail[i].x * r,
                      cy + st.trail[i].y * r, 1.6, ink, int(40 + 140 * i / st.trail.size()));
        }
        const int px = cx + int(std::lround(st.x * r)), py = cy + int(std::lround(st.y * r));
        play::disc(c, px, py, 8, l.panel);
        play::disc(c, px, py, 6, ink);
    }
}

void HwTest::top_buttons(Canvas& c) const {
    const auto& l = look();
    header(c, n_of(ticked_count(), required_count()), checklist_done());
    draw_device(c, {24, 52, 372, 300});
    // The stick on the right, with what it measured.
    const int cx = 512, cy = 136;
    draw_stick(c, cx, cy, 72);
    int y = 238;
    auto row = [&](const std::string& k, const std::string& v) {
        const std::string name = font().fit(tr(k), 16, 616 - 420 - font().measure(v, 16) - 4);
        kit::text(c, font(), 420, font().centred(16, y), name, 16, l.muted);
        kit::text(c, font(), 616, font().centred(16, y), v, 16, l.ink, 1);
        y += 22;
    };
    if (has_pad_) {
        // Each reading for the left stick, then the right one.
        auto both = [&](auto value) {
            if (single_stick_) {
                return value(sticks_[0]);
            }
            return value(sticks_[0]) + "  /  " + value(sticks_[1]);
        };
        const Stick& moved = sticks_[last_stick_];
        row(last_stick_ ? "Right stick" : "Left stick", fixed(moved.x, 2) + "  " + fixed(moved.y, 2));
        // "go round / go round" ran into the label: said once while neither has been.
        row("Reach", sticks_[0].range < 0 && sticks_[1].range < 0 ? tr("go round") : both([&](const Stick& st) {
                return st.range >= 0 ? percent(st.range) : tr("go round");
            }));
        row("Roundness error",
            both([&](const Stick& st) { return st.round >= 0 ? percent(st.round) : std::string("-"); }));
        row("Rests off centre",
            both([&](const Stick& st) { return st.rest >= 0 ? percent(st.rest) : std::string("-"); }));
    } else {
        row("Buttons from", tr("keyboard"));
        y += 22;
    }
    // The last presses, newest first: how long each was held and the gap before it.
    const Box log{412, 330, 204, 110};
    play::sunken(c, l, log, 12);
    if (log_.empty()) {
        centred_lines(c, font(), log.x + log.w / 2, log.y + log.h / 2, tr("Presses show here"), 16, log.w - 20,
                      l.muted);
    }
    int ly = log.y + 17;
    for (auto it = log_.rbegin(); it != log_.rend() && ly + 10 < log.y + log.h; ++it, ly += 19) {
        const bool newest = it == log_.rbegin();
        kit::text(c, font(), log.x + 12, font().centred(16, ly), item_label(it->item), 16, newest ? l.accent : l.ink);
        kit::text(c, font(), log.x + 124, font().centred(16, ly), std::to_string(it->held_ms) + " ms", 16, l.muted, 1);
        kit::text(c, font(), log.x + log.w - 12, font().centred(16, ly),
                  it->gap_ms >= 0 ? "+" + std::to_string(it->gap_ms) + " ms" : tr("first"), 16, l.muted, 1);
    }
    if (stamped_) {
        draw_stamp(c, stamp_box(), 255);
    } else if (!flying()) {
        const Box b = stamp_box();
        const bool drifts = drifting() >= 0;
        const std::string s = tr(drifts             ? "A stick does not rest in the middle"
                                 : checklist_done() ? "Let go of the sticks for a moment"
                                                    : "Press every button on the list below");
        centred_lines(c, font(), b.x + b.w / 2, b.y + b.h / 2, s, 20, b.w, drifts ? bad : l.muted);
    }
    if (!lr_captured()) {
        hints(c, {{"L R", tr("Pages")}});
    } else {
        kit::text(c, font(), 320, font().centred(16, 462),
                  font().fit(tr("Every button is listened to: tap a tab to leave"), 16, 616), 16, l.muted, 0);
    }
}

void HwTest::bottom_buttons(Canvas& c) const {
    const auto& l = look();
    for (int i = 0; i < item_count; i++) {
        if (!fitted(i)) {
            continue;
        }
        const Box b = item_box(i);
        const bool on = ticked_[i];
        Rgb fill = on ? play::mix(l.panel, good, l.dark ? 150 : 110) : play::mix(l.panel, l.line, l.dark ? 110 : 60);
        if (!required(i)) {
            fill = play::mix(l.panel, l.background, 160);
        }
        if (down_[i]) {
            fill = l.accent;
        }
        if (hold_flash_[i] > 0.01) {
            c.rounded_rect(b.x - 4, b.y - 4, b.w + 8, b.h + 8, 18, l.accent, int(80 * hold_flash_[i]));
        }
        play::raised(c, l, b.x, b.y, b.w, b.h, 14, fill, down_[i] ? 1 : 0, required(i));
        const Rgb ink = down_[i] ? l.on_accent : required(i) ? play::Look::ink_on(fill) : l.muted;
        const int dy = down_[i] ? 2 : 0;
        std::string name = item_label(i);
        if (i == iStick) {
            name = tr("Stick round");
        }
        if (i == iRStick) {
            name = tr("Right stick round");
        }
        if (i == iL3) {
            name = tr("L3 click");
        }
        if (i == iR3) {
            name = tr("R3 click");
        }
        if (!required(i)) {
            kit::text(c, font(), b.x + b.w / 2, font().centred(16, b.y + b.h / 2 - 9), font().fit(name, 16, b.w - 12),
                      16, ink, 0);
            kit::text(c, font(), b.x + b.w / 2, font().centred(16, b.y + b.h / 2 + 12),
                      font().fit(tr("handheld only"), 16, b.w - 12), 16, l.muted, 0);
            continue;
        }
        const int room = b.w - 12 - (on ? 32 : 0);
        const int size = font().measure(name, 24) <= room ? 24 : font().measure(name, 20) <= room ? 20 : 16;
        name = font().fit(name, size, room);
        const int tw = font().measure(name, size);
        const int total = tw + (on ? 32 : 0), x0 = b.x + (b.w - total) / 2;
        if (on) {
            play::disc(c, x0 + 11, b.y + b.h / 2 + dy, 12, good);
            play::icon(c, l, play::Icon::Check, x0 + 11, b.y + b.h / 2 + dy, 14, Rgb{255, 255, 255});
        }
        kit::text(c, font(), x0 + (on ? 32 : 0), font().centred(size, b.y + b.h / 2) + dy, name, size, ink);
    }
    // The system's own keys: shown, never waited for.
    kit::text(c, font(), 24, font().centred(16, 362), tr("The system's keys (not waited for)"), 16, l.muted);
    const bool seen[4] = {keys_.home, keys_.power, keys_.volume_up, keys_.volume_down};
    const char* names[4] = {"Home", "Power button", "Volume +", "Volume -"};
    const int w = (592 - 30) / 4;
    for (int k = 0; k < 4; k++) {
        const Box b{24 + k * (w + 10), 378, w, 40};
        play::sunken(c, l, b, 12);
        const std::string s = font().fit(tr(names[k]) + (seen[k] ? "  " + tr("seen") : ""), 16, b.w - 12);
        kit::text(c, font(), b.x + b.w / 2, font().centred(16, b.y + b.h / 2), s, 16, seen[k] ? good : l.muted, 0);
    }
    kit::text(c, font(), 320, font().centred(16, 446),
              font().fit(tr("Home closes this app, power sleeps, volume changes the level."), 16, 616), 16, l.muted, 0);
}

// ---- Touch ------------------------------------------------------------------------------------------------------

// A panel's square test: the cells to paint, green once answered.
void HwTest::draw_grid(Canvas& c, const Surface& sf, bool painting) const {
    const auto& l = look();
    const int gw = 640 / grid_cols, gh = 480 / grid_rows;
    for (int r = 0; r < grid_rows; r++) {
        for (int k = 0; k < grid_cols; k++) {
            const Box b{k * gw + 3, r * gh + 3, gw - 6, gh - 6};
            if (sf.grid[r * grid_cols + k]) {
                c.rounded_rect(b.x, b.y, b.w, b.h, 10, good, painting ? 255 : 110);
            } else if (painting) {
                c.rounded_rect(b.x, b.y, b.w, b.h, 10, l.line);
                c.rounded_rect(b.x + 2, b.y + 2, b.w - 4, b.h - 4, 8, l.panel);
            }
        }
    }
}

void HwTest::top_touch(Canvas& c) const {
    const auto& l = look();
    const Surface &low = surf_[0], &up = surf_[1];
    // The upper panel's own square test while the squares run (the RG DS: it has a touchscreen too).
    if (grid_mode_ && top_touch()) {
        c.fill(l.background);
        draw_grid(c, up, true);
        int cells = 0;
        for (bool b : up.grid) {
            cells += b;
        }
        if (up.grid_done) {
            note(c, {140, 196, 360, 88}, tr("Top screen done"), tr("Now the lower screen"));
        } else if (cells == 0) {
            const Box n{120, 196, 400, 88};
            play::soft_round(c, n.x, n.y + 4, n.w, n.h, 18, l.shadow(), l.dark ? 90 : 40);
            c.rounded_rect(n.x, n.y, n.w, n.h, 18, l.panel);
            kit::text(c, font(), 320, font().centred(24, 228), tr("Paint every square here too"), 24, l.ink, 0);
            kit::text(c, font(), 320, font().centred(16, 258),
                      font().fit(tr("This screen is a touchscreen as well"), 16, n.w - 24), 16, l.muted, 0);
        }
        for (const auto& f : up.fingers) {
            play::disc(c, int(f.x), int(f.y), 10, l.accent);
        }
        hints(c, {{"Y", tr("Stop")}, {"L R", tr("Pages")}});
        return;
    }
    // The lower panel at full size: where it was touched (the heat map), the strokes, the fingers now. The upper
    // panel's own touches over it in green.
    if (grid_mode_ || low.grid_done) {
        draw_grid(c, low, false);
    }
    const int cw = 640 / heat_cols, ch = 480 / heat_rows;
    for (int k = 0; k < 2; k++) {
        const Surface& sf = surf_[k];
        int most = 1;
        for (int v : sf.heat) {
            most = std::max(most, v);
        }
        for (int r = 0; r < heat_rows; r++) {
            for (int col = 0; col < heat_cols; col++) {
                const int v = sf.heat[size_t(r * heat_cols + col)];
                if (v) {
                    c.fill_rect(col * cw, r * ch, cw, ch, k ? good : l.accent,
                                26 + int(70 * std::sqrt(double(v) / most)));
                }
            }
        }
    }
    for (int k = 1; k < heat_cols; k++) {
        c.fill_rect(k * cw, 0, 1, 480, l.line, 70);
    }
    for (int r = 1; r < heat_rows; r++) {
        c.fill_rect(0, r * ch, 640, 1, l.line, 70);
    }
    for (int k = 0; k < 2; k++) {
        for (const auto& st : surf_[k].strokes) {
            const Rgb ink = k ? good : l.ink;
            if (st.size() == 1) {
                play::disc(c, int(st[0].x), int(st[0].y), 4, ink);
            }
            for (size_t i = 1; i < st.size(); i++) {
                kit::line(c, st[i - 1].x, st[i - 1].y, st[i].x, st[i].y, 2.6, ink);
            }
        }
    }
    for (const auto& f : low.fingers) {
        play::ring(c, int(f.x), int(f.y), 22, 3, 1, l.accent);
        play::disc(c, int(f.x), int(f.y), 5, l.accent);
    }
    for (const auto& f : up.fingers) {
        play::ring(c, int(f.x), int(f.y), 22, 3, 1, good);
        play::disc(c, int(f.x), int(f.y), 5, good);
    }
    // The readings, on chips over the map: the lower panel's, then the upper one's.
    int x = 16;
    auto put = [&](const std::string& s, bool accent) {
        x += play::chip(c, l, font(), x, 24, s, accent) + 8;
    };
    int cells = 0, covered = 0, top_covered = 0;
    for (bool b : low.grid) {
        cells += b;
    }
    for (int v : low.heat) {
        covered += v > 0;
    }
    for (int v : up.heat) {
        top_covered += v > 0;
    }
    if (grid_mode_) {
        put(fill(tr("{0} of {1} squares"), {std::to_string(cells), std::to_string(grid_cols * grid_rows)}), true);
    } else {
        put(fill(tr("{0} covered"), {percent(covered / double(low.heat.size()))}), false);
    }
    put(fill(tr("{0} reports/s"), {std::to_string(int(low.rate > 0 ? low.rate : low.best_rate))}), low.rate > 0);
    put(low.jitter >= 0 ? fill(tr("jitter {0} px"), {fixed(low.jitter, 2)}) : tr("hold still for jitter"), false);
    put(fill(tr("{0} / {1} fingers"), {std::to_string(low.fingers.size()), std::to_string(low.max_fingers)}),
        low.fingers.size() > 1);
    if (top_touch() && (top_covered || !up.fingers.empty())) {
        play::chip(c, l, font(), 16, 56,
                   fill(tr("Top screen: {0} covered"), {percent(top_covered / double(up.heat.size()))}), true);
    }
    if (low.strokes.empty() && up.strokes.empty() && !grid_mode_ && low.fingers.empty()) {
        kit::text(c, font(), 320, font().centred(24, 230),
                  top_touch() ? tr("Draw on either screen") : tr("Draw on the lower screen"), 24, l.muted, 0);
    }
    for (int k = 0; k < 40; k++) {
        c.fill_rect(0, 440 + k, 640, 1, l.background, std::min(235, k * 24));
    }
    if (grid_mode_) {
        hints(c, {{"Y", tr("Stop")}, {"L R", tr("Pages")}});
    } else {
        hints(c, {{"X", tr("Clear")}, {"Y", tr("Square test")}, {"L R", tr("Pages")}});
    }
}

void HwTest::bottom_touch(Canvas& c) const {
    const auto& l = look();
    const Surface& low = surf_[0];
    if (grid_mode_) {
        // Paint every square: the whole panel, edges included, nothing else on it.
        c.fill(l.background);
        draw_grid(c, low, true);
        int cells = 0;
        for (bool b : low.grid) {
            cells += b;
        }
        if (low.grid_done) {
            note(c, {140, 196, 360, 88}, tr("Lower screen done"), tr("Now the top screen"));
        } else if (cells == 0) {
            const Box n{140, 196, 360, 88};
            play::soft_round(c, n.x, n.y + 4, n.w, n.h, 18, l.shadow(), l.dark ? 90 : 40);
            c.rounded_rect(n.x, n.y, n.w, n.h, 18, l.panel);
            kit::text(c, font(), 320, font().centred(24, 228), tr("Paint every square"), 24, l.ink, 0);
            kit::text(c, font(), 320, font().centred(16, 258), tr("Slide a finger over the whole screen"), 16, l.muted,
                      0);
        }
        if (stop_shown_) {
            const int gw = 640 / grid_cols, gh = 480 / grid_rows;
            tile(c, {stop_cell_ % grid_cols * gw + 3, stop_cell_ / grid_cols * gh + 3, gw - 6, gh - 6}, tr("Stop"),
                 true, false);
        }
        for (const auto& f : low.fingers) {
            play::disc(c, int(f.x), int(f.y), 10, l.accent);
        }
        return;
    }
    // Free drawing, every finger.
    for (const auto& st : low.strokes) {
        if (st.size() == 1) {
            play::disc(c, int(st[0].x), int(st[0].y), 5, l.accent);
        }
        for (size_t k = 1; k < st.size(); k++) {
            kit::line(c, st[k - 1].x, st[k - 1].y, st[k].x, st[k].y, 4, l.accent);
        }
    }
    for (const auto& f : low.fingers) {
        play::disc(c, int(f.x), int(f.y), 26, l.accent, 60);
        play::disc(c, int(f.x), int(f.y), 8, l.accent);
    }
    if (low.strokes.empty()) {
        kit::text(c, font(), 320, font().centred(20, 250), tr("Draw here with one finger or more"), 20, l.muted, 0);
    }
    tile(c, clear_box(), tr("Clear"), false, focused(0), "", 0, 20);
    tile(c, grid_button_box(), tr("Squares"), false, focused(1), "", 0, 20);
}

// ---- Screens ----------------------------------------------------------------------------------------------------

void HwTest::draw_pattern(Canvas& c, int pattern) const {
    const int w = c.pixel_w(), h = c.pixel_h();
    uint32_t* px = c.data();
    auto put = [&](int x, int y, int r, int g, int b) {
        px[size_t(y) * w + x] = Rgb{uint8_t(r), uint8_t(g), uint8_t(b)}.px();
    };
    switch (pattern) {
    case 0:
        c.fill({255, 255, 255});
        break;
    case 1:
        c.fill({0, 0, 0});
        break;
    case 2:
        c.fill({255, 0, 0});
        break;
    case 3:
        c.fill({0, 255, 0});
        break;
    case 4:
        c.fill({0, 0, 255});
        break;
    case 5:
        c.fill({128, 128, 128});
        break;
    case 6: // sixteen grey steps
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                const int v = std::min(255, (x * 16 / w) * 17);
                put(x, y, v, v, v);
            }
        }
        break;
    case 7: // a smooth ramp, one level per pixel column: banding shows as steps
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                const int v = x * 255 / std::max(1, w - 1);
                put(x, y, v, v, v);
            }
        }
        break;
    case 8: // red, green, blue and white ramps in four bands
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                const int v = x * 255 / std::max(1, w - 1), band = y * 4 / h;
                put(x, y, band == 0 || band == 3 ? v : 0, band == 1 || band == 3 ? v : 0,
                    band == 2 || band == 3 ? v : 0);
            }
        }
        break;
    case 9: // every other pixel: the panel's own pixels
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                const int v = (x + y) & 1 ? 255 : 0;
                put(x, y, v, v, v);
            }
        }
        break;
    case 10: // 16 layout units: geometry and scaling
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                const int v = ((x * 640 / w / 16) + (y * 480 / h / 16)) & 1 ? 235 : 20;
                put(x, y, v, v, v);
            }
        }
        break;
    default:
        break;
    }
}

void HwTest::draw_sync(Canvas& c, Screen s) const {
    // Both panels drawn from the same clock each step. Side by side: a bar at the same x on both, so a panel that
    // shows its frame late draws it behind the other. Over the hinge: a bar runs down the top, through the gap and on
    // down the bottom at one speed.
    c.fill({0, 0, 0});
    const double t = (now() - sync_at_) / 1000.0;
    const Rgb ruler{90, 90, 90}, bar{255, 255, 255}, ink{200, 200, 200};
    if (sync_ == 1) {
        for (int x = 0; x < 640; x += 20) {
            c.fill_rect(x, s == Screen::Top ? 440 : 0, 1, x % 100 == 0 ? 40 : 18, ruler);
        }
        const double x = std::fmod(t * 480, 640 + 24) - 24;
        c.fill_rect(int(x), 0, 24, 480, bar);
    } else {
        const double span = 480 * 2 + kit::hinge, y = std::fmod(t * 520, span + 40) - 40;
        const double local = s == Screen::Top ? y : y - (480 + kit::hinge);
        c.fill_rect(0, int(local), 640, 40, bar);
        for (int y0 = 0; y0 < 480; y0 += 20) {
            c.fill_rect(0, y0, y0 % 100 == 0 ? 40 : 18, 1, ruler);
        }
    }
    if (s == Screen::Top) {
        const std::string what = tr(sync_ == 1 ? "Side by side: the two bars should stay in line"
                                               : "Over the hinge: no jump or pause in the gap");
        kit::text(c, font(), 320, font().centred(20, 28), font().fit(what, 20, 620), 20, ink, 0);
    } else {
        kit::text(c, font(), 320, font().centred(16, 300), tr("X: other sweep   A, B or a tap: stop"), 16, ink, 0);
    }
}

void HwTest::pattern_caption(Canvas& c) const {
    const auto& l = look();
    const uint32_t age = now() - pattern_at_;
    if (age >= caption_ms()) {
        return;
    }
    const double a = std::min(1.0, (caption_ms() - age) / 500.0);
    const std::string s = tr(pattern_names[pattern_]) + "   " + n_of(pattern_ + 1, pattern_count);
    const int w = font().measure(s, 20) + 40;
    const int alpha = int(255 * std::clamp(a, 0.0, 1.0));
    play::soft_round(c, 320 - w / 2, 412 + 4, w, 44, 22, l.shadow(), alpha * 60 / 255);
    c.rounded_rect(320 - w / 2, 412, w, 44, 22, l.panel, alpha);
    kit::text(c, font(), 320, font().centred(20, 434), s, 20, l.ink, 0, alpha);
}

void HwTest::top_screens(Canvas& c) const {
    if (sync_) {
        return draw_sync(c, Screen::Top);
    }
    if (target_ != OnBottom) {
        draw_pattern(c, pattern_);
        pattern_caption(c);
        return;
    }
    header(c, tr(target_names[target_]), true);
    note(c, {24, 120, 592, 200}, fill(tr("{0} on the lower screen"), {tr(pattern_names[pattern_])}),
         tr("Look for pixels that stay dark or lit, and for bands in the ramps."));
    hints(c, {{"A", tr("Next")}, {"B", tr("Back")}, {"Y", tr("Screen")}, {"X", tr("Sync")}});
}

void HwTest::bottom_screens(Canvas& c) const {
    const auto& l = look();
    if (sync_) {
        return draw_sync(c, Screen::Bottom);
    }
    if (target_ != OnTop) {
        draw_pattern(c, pattern_);
        pattern_caption(c);
        if (now() - pattern_at_ < caption_ms()) {
            const double a = std::min(1.0, (caption_ms() - (now() - pattern_at_)) / 500.0);
            const std::string s = font().fit(tr("Hold a finger here to go back"), 20, 580);
            const int w = font().measure(s, 20) + 40, alpha = int(255 * std::clamp(a, 0.0, 1.0));
            c.rounded_rect(320 - w / 2, 358, w, 44, 22, l.panel, alpha);
            kit::text(c, font(), 320, font().centred(20, 380), s, 20, l.ink, 0, alpha);
        }
        return;
    }
    // The patterns as swatches, the sync test last.
    for (int i = 0; i <= pattern_count; i++) {
        const Box b = swatch_box(i);
        const bool on = i == pattern_;
        if (on) {
            ring_focus(c, b, 14);
        }
        if (i == pattern_count) {
            tile(c, b, tr("Sync test"), false, false, tr("across the hinge"), 0, 20);
            continue;
        }
        play::raised(c, l, b.x, b.y, b.w, b.h, 14, l.panel);
        // A little of the pattern itself in the swatch.
        Canvas mini;
        mini.resize_like(c, b.w - 16, 28);
        draw_pattern(mini, i);
        c.paste(mini, b.x + 8, b.y + 8);
        c.fill_rect(b.x + 8, b.y + 8, b.w - 16, 1, l.line);
        c.fill_rect(b.x + 8, b.y + 35, b.w - 16, 1, l.line);
        c.fill_rect(b.x + 8, b.y + 8, 1, 28, l.line);
        c.fill_rect(b.x + b.w - 9, b.y + 8, 1, 28, l.line);
        kit::text(c, font(), b.x + b.w / 2, font().centred(16, b.y + 54),
                  font().fit(tr(pattern_names[i]), 16, b.w - 12), 16, on ? l.accent : l.ink, 0);
    }
    kit::text(c, font(), 24, font().centred(16, 316), tr("Show on"), 16, l.muted);
    play::sunken(c, l, {24, 326, 592, 58}, 29);
    for (int i = 0; i < 3; i++) {
        const Box b = target_box(i);
        if (i == target_) {
            play::raised(c, l, b.x, b.y + 1, b.w, b.h - 2, (b.h - 2) / 2, l.accent, 0, false);
        }
        kit::text(c, font(), b.x + b.w / 2, font().centred(20, b.y + b.h / 2), tr(target_names[i]), 20,
                  i == target_ ? l.on_accent : l.muted, 0);
    }
    draw_question(c);
    hints(c, {{"A", tr("Next")}, {"B", tr("Back")}, {"Y", tr("Screen")}, {"X", tr("Sync")}});
}

// ---- Sound ------------------------------------------------------------------------------------------------------

void HwTest::top_sound(Canvas& c) const {
    const auto& l = look();
    header(c, audio_driver().empty() ? "" : "SDL " + audio_driver(), false);
    // Speakers: two cones that sound when their side plays.
    const double progress = playing_ >= 0 ? std::clamp((now() - play_at_) / (play_seconds_ * 1000), 0.0, 1.0) : 0;
    const bool left = playing_ == sLeft || playing_ == sBoth || playing_ == sSweep || playing_ == sPlayBack;
    const bool right = playing_ == sRight || playing_ == sBoth || playing_ == sSweep || playing_ == sPlayBack;
    const Box sp{24, 52, 592, 150};
    play::card(c, l, sp);
    auto speaker = [&](int cx, int cy, bool on, const char* name) {
        if (on) {
            const double pulse = std::fmod(progress * play_seconds_ * 3, 1.0);
            play::ring(c, cx, cy, 44 + int(pulse * 14), 3, 1, l.accent, int(200 * (1 - pulse)));
        }
        play::disc(c, cx, cy, 40, on ? l.accent : play::mix(l.panel, l.line, l.dark ? 150 : 90));
        play::disc(c, cx, cy, 26, play::mix(on ? l.accent : l.panel, l.background, 80));
        play::disc(c, cx, cy, 10, on ? l.on_accent : l.muted);
        kit::text(c, font(), cx, font().centred(16, cy + 62), tr(name), 16, on ? l.ink : l.muted, 0);
    };
    speaker(sp.x + 84, sp.y + 64, left, "Left");
    speaker(sp.x + sp.w - 84, sp.y + 64, right, "Right");
    // In between: what plays, and for the sweep where it is on a log scale of frequency.
    const int mx = sp.x + 170, mw = sp.w - 340, my = sp.y + 44;
    if (playing_ >= 0) {
        std::string what = tr(playing_ == sSweep ? "Sweep" : playing_ == sPlayBack ? "Your recording" : "1 kHz tone");
        double hz = 1000;
        if (playing_ == sSweep) {
            hz = sweep_from * std::pow(sweep_to / sweep_from, progress);
        }
        kit::text(c, font(), mx + mw / 2, font().centred(24, my), what, 24, l.ink, 0);
        if (playing_ != sPlayBack) {
            kit::text(c, font(), mx + mw / 2, font().centred(20, my + 32),
                      hz >= 1000 ? fixed(hz / 1000, hz < 10000 ? 1 : 0) + " kHz" : std::to_string(int(hz)) + " Hz", 20,
                      l.accent, 0);
        }
        play::meter(c, l, {mx, my + 56, mw, 14}, progress, l.accent);
    } else {
        kit::text(c, font(), mx + mw / 2, font().centred(20, my + 6), tr("Play a tone below"), 20, l.muted, 0);
        kit::text(c, font(), mx + mw / 2, font().centred(16, my + 34), tr("Each side alone, then a sweep"), 16, l.muted,
                  0);
    }
    // The microphone: its level, the live waveform and the recording.
    const Box mic{24, 214, 592, 214};
    play::card(c, l, mic);
    const double lo = -70;
    const double frac = std::clamp((level_db_ - lo) / -lo, 0.0, 1.0),
                 hold = std::clamp((peak_hold_db_ - lo) / -lo, 0.0, 1.0);
    kit::text(c, font(), mic.x + 16, font().centred(20, mic.y + 24), tr("Microphone"), 20, l.ink);
    const std::string reading =
        mic_ ? (level_db_ <= -100 ? tr("silence") : std::to_string(int(std::lround(level_db_))) + " dB")
             : (mic_peak_db_ > -150 ? fill(tr("loudest {0} dB"), {std::to_string(int(std::lround(mic_peak_db_)))})
                                    : tr("off"));
    kit::text(c, font(), mic.x + mic.w - 16, font().centred(20, mic.y + 24), reading, 20, mic_ ? l.accent : l.muted, 1);
    const Box bar{mic.x + 16, mic.y + 44, mic.w - 32, 16};
    play::meter(c, l, bar, mic_ ? frac : 0, frac > .9 ? warn : l.accent);
    if (mic_) {
        c.fill_rect(bar.x + int(hold * bar.w) - 1, bar.y, 3, bar.h, l.ink, 200);
    }
    // The waveform: the last 25 ms.
    const Box wv{mic.x + 16, mic.y + 70, mic.w - 32, 72};
    play::sunken(c, l, wv, 10);
    if (mic_) {
        c.fill_rect(wv.x + 8, wv.y + wv.h / 2, wv.w - 16, 1, l.line);
    }
    if (mic_ && !wave_.empty()) {
        std::vector<double> xs, ys;
        const size_t n = std::min<size_t>(wave_.size(), 1200);
        const size_t from = wave_.size() - n;
        float peak = .02f;
        for (size_t k = from; k < wave_.size(); k++) {
            peak = std::max(peak, std::abs(wave_[k]));
        }
        for (int k = 0; k < wv.w - 16; k++) {
            const float v = wave_[from + size_t(k) * n / size_t(wv.w - 16)] / peak;
            xs.push_back(wv.x + 8 + k);
            ys.push_back(wv.y + wv.h / 2 - v * (wv.h / 2 - 8));
        }
        kit::polyline(c, xs, ys, 1.8, l.accent);
    } else if (!mic_) {
        kit::text(c, font(), wv.x + wv.w / 2, font().centred(16, wv.y + wv.h / 2), tr("Speak or blow while it listens"),
                  16, l.muted, 0);
    }
    // The recording: its envelope, filling while it records, a playhead while it plays back.
    const Box clip{mic.x + 16, mic.y + 152, mic.w - 32, 46};
    play::sunken(c, l, clip, 10);
    const size_t total = size_t(record_seconds * kit::audio_rate);
    if (!rec_.empty()) {
        float peak = 1e-4f;
        for (float v : rec_) {
            peak = std::max(peak, std::abs(v));
        }
        const int cols = (clip.w - 16) / 3;
        for (int k = 0; k < cols; k++) {
            const size_t a = size_t(k) * total / size_t(cols), b = size_t(k + 1) * total / size_t(cols);
            if (a >= rec_.size()) {
                break;
            }
            float m = 0;
            for (size_t i = a; i < std::min(b, rec_.size()); i++) {
                m = std::max(m, std::abs(rec_[i]));
            }
            const int h = std::max(2, int(m / peak * (clip.h - 14)));
            c.fill_rect(clip.x + 8 + k * 3, clip.y + clip.h / 2 - h / 2, 2, h, l.accent);
        }
        if (playing_ == sPlayBack) {
            c.fill_rect(clip.x + 8 + int(progress * (clip.w - 16)), clip.y + 4, 2, clip.h - 8, l.ink);
        }
    } else {
        kit::text(c, font(), clip.x + clip.w / 2, font().centred(16, clip.y + clip.h / 2),
                  mic_ == 1 ? tr("Recording...") : tr("No recording yet"), 16, l.muted, 0);
    }
    if (mic_ == 1) {
        const double p = std::clamp((now() - mic_at_) / (record_seconds * 1000), 0.0, 1.0);
        c.fill_rect(clip.x + 8 + int(p * (clip.w - 16)), clip.y + 4, 2, clip.h - 8, bad);
    }
    hints(c, {{"A", tr("Play")}, {"B", tr("Stop")}, {"L R", tr("Pages")}});
}

void HwTest::bottom_sound(Canvas& c) const {
    const auto& l = look();
    kit::text(c, font(), 24, font().centred(16, 80), tr("Speakers"), 16, l.muted);
    kit::text(c, font(), 24, font().centred(16, 220), tr("Microphone"), 16, l.muted);
    const char* subs[sound_count] = {"1 kHz",          "1 kHz",  "1 kHz",     "100 Hz - 12 kHz",
                                     "then play back", "louder", "live meter"};
    for (int i = 0; i < sound_count; i++) {
        const bool on = playing_ == i || (i == sRecord && mic_ == 1) || (i == sListen && mic_ == 2);
        std::string label = sound_names[i];
        if (i == sListen && mic_ == 2) {
            label = "Stop";
        }
        if (i == sRecord && mic_ == 1) {
            label = "Recording";
        }
        tile(c, sound_box(i), tr(label), on, focused(i), tr(subs[i]), on ? .6 : 0, 24);
    }
    std::string status = sound_note_;
    Rgb ink = sound_note_ok_ ? l.muted : bad;
    if (status.empty()) {
        ink = l.muted;
        if (mic_ == 1) {
            status = tr("Recording: speak now");
        } else if (mic_ == 2) {
            status = tr("Listening: speak, clap or blow");
        } else if (playing_ >= 0) {
            status = tr("Playing: listen to each side");
        } else if (audio_driver().empty()) {
            status = tr("Nothing is opened until you play or listen");
        } else if (!audio_open()) {
            status = tr("Sound is free again");
        }
    }
    if (!status.empty()) {
        const Box s{24, 322, 592, 44};
        play::sunken(c, l, s, 14);
        kit::text(c, font(), 320, font().centred(20, s.y + s.h / 2), font().fit(status, 20, s.w - 24), 20, ink, 0);
    }
    // Where the sound goes, and the level: a silent speaker is often a jack in use or the volume at nothing.
    std::string jack;
    if (jack_.readable) {
        jack = jack_.plugged ? tr("Headphones plugged in: the sound goes to them") : tr("Headphones: not plugged in");
    } else if (!jack_.path.empty()) {
        jack = tr("Headphones: the jack cannot be read");
    }
    if (!jack.empty()) {
        kit::text(c, font(), 320, font().centred(16, 384), font().fit(jack, 16, 592), 16,
                  jack_.plugged ? l.accent : l.muted, 0);
    }
    kit::text(c, font(), 320, font().centred(16, 406),
              font().fit(tr("Hear nothing? Turn the volume up with Volume +."), 16, 592), 16, l.muted, 0);
    draw_question(c);
}

// ---- Rumble -----------------------------------------------------------------------------------------------------

void HwTest::top_rumble(Canvas& c) const {
    const auto& l = look();
    const bool motor = const_cast<rgds::Haptics&>(motor_).available();
    header(c, fill(tr("{0}% strength"), {std::to_string(strength_steps[strength_])}), true);
    const Box tl{24, 120, 592, 220};
    play::card(c, l, tl);
    if (haptic_ < 0 && level_ < 0) {
        kit::text(c, font(), 24, font().centred(28, 84), tr("Nothing playing"), 28, l.muted);
        kit::text(c, font(), tl.x + tl.w / 2, font().centred(20, tl.y + tl.h / 2), tr("Tap a pattern below to feel it"),
                  20, l.muted, 0);
    } else if (level_ >= 0) {
        kit::text(c, font(), 616, font().centred(16, 84), tr("Held rumble, as games use it"), 16, l.muted, 1);
        kit::text(c, font(), 24, font().centred(28, 84),
                  fill(tr("Rumble {0}%"), {std::to_string(rumble_levels[level_])}), 28, l.ink);
        const double p = std::clamp((now() - haptic_at_) / 600.0, 0.0, 1.0);
        const int h = int((tl.h - 60) * rumble_levels[level_] / 100.0);
        c.rounded_rect(tl.x + 20, tl.y + tl.h - 30 - h, int((tl.w - 40)), h, 8, l.accent, 90);
        c.rounded_rect(tl.x + 20, tl.y + tl.h - 30 - h, int((tl.w - 40) * p), h, 8, l.accent);
    } else {
        if (!flying()) {
            kit::text(c, font(), 24, font().centred(28, 84), tr(haptic_name(haptic_)), 28, l.ink);
        }
        // The pulses on a time line: bar width = how long, height = how hard.
        const auto ps = pulses(haptic_);
        const double end = ps.empty() ? 100 : ps.back()[0] + ps.back()[1];
        const double span = std::max(200.0, std::ceil(end / 100) * 100);
        const Box g{tl.x + 20, tl.y + 20, tl.w - 40, tl.h - 60};
        for (int ms = 0; ms <= int(span); ms += 50) {
            const int x = g.x + int(ms / span * g.w);
            c.fill_rect(x, g.y, 1, g.h, l.line, ms % 100 ? 60 : 140);
            if (ms % 100 == 0) {
                kit::text(c, font(), x, font().centred(16, g.y + g.h + 18), std::to_string(ms) + " ms", 16, l.muted,
                          ms == 0               ? -1
                          : ms + 50 > int(span) ? 1
                                                : 0);
            }
        }
        for (const auto& p : ps) {
            const int x = g.x + int(p[0] / span * g.w), w = std::max(4, int(p[1] / span * g.w));
            const int h = int(g.h * p[2]);
            c.rounded_rect(x, g.y + g.h - h, w, h, 4, l.accent);
        }
        const double at = now() - haptic_at_;
        if (at <= span) {
            c.fill_rect(g.x + int(at / span * g.w), g.y - 4, 2, g.h + 8, l.ink);
        }
    }
    kit::text(c, font(), 320, font().centred(16, 372),
              font().fit(motor ? tr("Felt through the motor at this strength, apart from the Menu haptics setting")
                               : tr("No motor on this computer: the pattern is drawn, not felt"),
                         16, 616),
              16, l.muted, 0);
    hints(c, {{"A", tr("Play")}, {"B", tr("Stop")}, {"L R", tr("Pages")}});
}

void HwTest::bottom_rumble(Canvas& c) const {
    for (int i = 0; i < 4; i++) {
        tile(c, strength_box(i), std::to_string(strength_steps[i]) + "%", i == strength_, focused(100 + i), "", 0, 20);
    }
    for (int i = 0; i < pattern_total; i++) {
        tile(c, haptic_box(i), tr(haptic_name(i)), i == haptic_, focused(i), "", i == haptic_ ? .6 : 0, 16);
    }
    for (int i = 0; i < 3; i++) {
        tile(c, level_box(i), fill(tr("Rumble {0}%"), {std::to_string(rumble_levels[i])}), i == level_,
             focused(200 + i), "", i == level_ ? .6 : 0, 20);
    }
    draw_question(c);
}

// ---- Battery ----------------------------------------------------------------------------------------------------

void HwTest::top_battery(Canvas& c) const {
    const auto& l = look();
    const hw::Supply* bat = nullptr;
    for (const auto& s : supplies_) {
        if (s.battery()) {
            bat = &s;
        }
    }
    if (!bat) {
        header(c);
        note(c, {24, 120, 592, 200}, tr("Not on this computer"),
             supplies_.empty() ? fill(tr("No power supplies under {0}"), {hw::power_root()})
                               : tr("No battery among the power supplies"));
        hints(c, {{"L R", tr("Pages")}});
        return;
    }
    header(c, bat->status.empty() ? "" : tr(bat->status), bat->status == "Charging");
    // The big number and the four readings.
    kit::text(c, font(), 24, font().centred(36, 84),
              std::isnan(bat->capacity) ? "-" : std::to_string(int(bat->capacity)) + "%", 36, l.ink);
    if (!std::isnan(bat->capacity)) {
        play::meter(c, l, {140, 74, 200, 20}, bat->capacity / 100, bat->capacity < 15 ? bad : good);
    }
    auto reading = [&](int x, const std::string& name, const std::string& v) {
        kit::text(c, font(), x, font().centred(16, 118), tr(name), 16, l.muted);
        kit::text(c, font(), x, font().centred(24, 144), v, 24, l.ink);
    };
    const double watts = bat->volts * bat->amps;
    reading(24, "Voltage", std::isnan(bat->volts) ? "-" : fixed(bat->volts, 3) + " V");
    reading(176, "Current", std::isnan(bat->amps) ? "-" : std::to_string(int(std::lround(bat->amps * 1000))) + " mA");
    reading(328, "Power", std::isnan(watts) ? "-" : fixed(std::abs(watts), 2) + " W");
    reading(480, "Temperature", std::isnan(bat->celsius) ? "-" : fixed(bat->celsius, 1) + " C");
    // The chart of the chosen reading since this page opened.
    const Box g{24, 176, 592, 262};
    play::card(c, l, g);
    const char* names[] = {"Charge", "Current", "Voltage", "Temperature"};
    const char* units[] = {"%", " mA", " V", " C"};
    auto value = [&](const Sample& s) {
        switch (series_) {
        case 0:
            return s.capacity;
        case 1:
            return s.amps * 1000;
        case 2:
            return s.volts;
        default:
            return s.celsius;
        }
    };
    double lo = 1e18, hi = -1e18;
    for (const auto& s : samples_) {
        if (!std::isnan(value(s))) {
            lo = std::min(lo, value(s)), hi = std::max(hi, value(s));
        }
    }
    kit::text(c, font(), g.x + 16, font().centred(20, g.y + 22), tr(names[series_]), 20, l.ink);
    const std::string span = samples_.empty() ? "" : std::to_string(int(samples_.back().t)) + " s";
    kit::text(c, font(), g.x + g.w - 16, font().centred(16, g.y + 22), span, 16, l.muted, 1);
    if (hi < lo) {
        kit::text(c, font(), g.x + g.w / 2, font().centred(16, g.y + g.h / 2), tr("Not reported"), 16, l.muted, 0);
    } else {
        const int decimals = series_ == 2 ? 3 : series_ == 3 ? 1 : 0;
        if (hi - lo < (series_ == 2 ? .01 : 1)) {
            const double mid = (hi + lo) / 2;
            lo = mid - (series_ == 2 ? .005 : 1), hi = mid + (series_ == 2 ? .005 : 1);
        }
        const Box p{g.x + 70, g.y + 44, g.w - 90, g.h - 64};
        kit::text(c, font(), p.x - 10, font().centred(16, p.y), fixed(hi, decimals) + units[series_], 16, l.muted, 1);
        kit::text(c, font(), p.x - 10, font().centred(16, p.y + p.h), fixed(lo, decimals) + units[series_], 16, l.muted,
                  1);
        c.fill_rect(p.x, p.y, p.w, 1, l.line, 120);
        c.fill_rect(p.x, p.y + p.h, p.w, 1, l.line, 120);
        const double t0 = samples_.front().t, t1 = std::max(t0 + 30, samples_.back().t);
        std::vector<double> xs, ys;
        for (const auto& s : samples_) {
            xs.push_back(p.x + (s.t - t0) / (t1 - t0) * p.w);
            ys.push_back(std::isnan(value(s)) ? NAN : p.y + p.h - (value(s) - lo) / (hi - lo) * p.h);
        }
        kit::polyline(c, xs, ys, 2.4, l.accent);
        if (!xs.empty() && !std::isnan(ys.back())) {
            play::disc(c, int(xs.back()), int(ys.back()), 5, l.accent);
        }
    }
    hints(c, {{"L R", tr("Pages")}});
}

void HwTest::bottom_battery(Canvas& c) const {
    const auto& l = look();
    kit::text(c, font(), 24, font().centred(16, 78), tr("Chart above"), 16, l.muted);
    const char* names[] = {"Charge", "Current", "Voltage", "Temperature"};
    for (int i = 0; i < 4; i++) {
        tile(c, series_box(i), tr(names[i]), i == series_, focused(i), "", 0, 20);
    }
    kit::text(c, font(), 24, font().centred(16, 162), tr("Power supplies"), 16, l.muted);
    int y = 174;
    if (supplies_.empty()) {
        const Box b{24, y, 592, 48};
        play::sunken(c, l, b, 14);
        kit::text(c, font(), 320, font().centred(20, b.y + 24), tr("Not on this computer"), 20, l.muted, 0);
        y += 58;
    }
    for (const auto& s : supplies_) {
        if (y > 330) {
            break;
        }
        const Box b{24, y, 592, 48};
        play::card(c, l, b);
        kit::text(c, font(), b.x + 16, font().centred(20, b.y + 24), s.name, 20, l.ink);
        std::string v = tr(s.type);
        if (s.online >= 0) {
            v += ", " + tr(s.online ? "connected" : "not connected");
        }
        if (!s.status.empty()) {
            v += ", " + tr(s.status);
        }
        kit::text(c, font(), b.x + b.w - 16, font().centred(16, b.y + 24), font().fit(v, 16, 360), 16, l.muted, 1);
        y += 56;
    }
    // The lid, under the supplies.
    const Box lid{24, std::min(y + 4, 384), 592, 72};
    play::card(c, l, lid);
    kit::text(c, font(), lid.x + 16, font().centred(20, lid.y + 24), tr("Lid"), 20, l.ink);
    std::string state, more;
    // Closing the lid sleeps the handheld, so this page can only ever see it open: it is not a test here.
    if (lid_.path.empty() || !lid_.readable) {
        state = "Not tested here", more = "Closing it puts the handheld to sleep; the system handles it";
    } else {
        state = lid_.closed ? "Closed" : "Open", more = lid_.path;
    }
    kit::text(c, font(), lid.x + lid.w - 16, font().centred(20, lid.y + 24), tr(state), 20,
              lid_.readable ? l.accent : l.muted, 1);
    kit::text(c, font(), lid.x + 16, font().centred(16, lid.y + 52), font().fit(tr(more), 16, lid.w - 32), 16, l.muted);
}

// ---- Report -----------------------------------------------------------------------------------------------------

void HwTest::top_report(Canvas& c) const {
    const auto& l = look();
    int works = 0, problems = 0;
    for (int i = 0; i < check_count; i++) {
        works += verdict(i) == 1, problems += verdict(i) == 2;
    }
    header(c,
           problems ? fill(tr(problems == 1 ? "{0} problem" : "{0} problems"), {std::to_string(problems)})
                    : fill(tr("{0} of {1} work"), {std::to_string(works), std::to_string(check_count)}),
           problems == 0 && works == check_count);
    // The report as it will be saved, on paper, scrolled by report_scroll_ lines (Y or a finger on this panel).
    const Box p{24, 52, 592, 372};
    play::soft_round(c, p.x, p.y + 4, p.w, p.h, 10, l.shadow(), l.dark ? 80 : 26);
    const Rgb paper = l.dark ? play::mix(l.panel, l.background, 60) : play::mix(l.panel, Rgb{255, 253, 246}, 160);
    c.rounded_rect(p.x, p.y, p.w, p.h, 10, paper);
    std::istringstream lines(shown_report());
    int y = p.y + 22, index = 0;
    bool more = false;
    for (std::string line; std::getline(lines, line); index++) {
        if (index < report_scroll_) {
            continue;
        }
        if (y >= p.y + p.h - 8) {
            more = true;
            continue;
        }
        if (line.empty()) {
            y += 8;
            continue;
        }
        const bool heading = line[0] != ' ' && line.find(':') == std::string::npos;
        const bool first = index == 0;
        Rgb ink = heading || first ? l.ink : l.muted;
        if (line.find(": Problem") != std::string::npos) {
            ink = bad;
        } else if (line.find(": Works") != std::string::npos) {
            ink = play::mix(l.ink, good, 160);
        }
        kit::text(c, font(), p.x + 16, font().centred(16, y), font().fit(line, 16, p.w - 32), 16, ink);
        y += 19;
    }
    if (more) {
        for (int k = 0; k < 24; k++) {
            c.fill_rect(p.x + 4, p.y + p.h - 28 + k, p.w - 8, 1, paper, k * 10);
        }
    }
    // Where report.txt is (on the data partition, for USB or file sharing), once saved.
    if (!saved_path_.empty()) {
        kit::text(c, font(), 320, font().centred(16, 438), font().fit(fill(tr("Saved to {0}"), {saved_path_}), 16, 600),
                  16, l.accent, 0);
    }
    std::vector<kit::Hint> hs = {{"A", tr("Change")}, {"START", tr("Save report")}};
    if (more || report_scroll_ > 0) {
        hs.push_back({"Y", tr(more ? "More" : "Top")});
    }
    hs.push_back({"L R", tr("Pages")});
    hints(c, hs);
}

void HwTest::bottom_report(Canvas& c) const {
    const auto& l = look();
    for (int i = 0; i < check_count; i++) {
        const Box b = check_box(i);
        const int v = verdict(i);
        if (focused(i)) {
            ring_focus(c, b, 14);
        }
        play::card(c, l, b);
        kit::text(c, font(), b.x + 16, font().centred(20, b.y + b.h / 2), tr(check_names[i]), 20, l.ink);
        const auto lines = two_lines(font(), detail(i, true), 16, 264);
        int y = b.y + b.h / 2 - 9 * int(lines.size() - 1);
        for (const auto& line : lines) {
            kit::text(c, font(), b.x + 160, font().centred(16, y), line, 16, l.muted);
            y += 18;
        }
        const Box vb = verdict_box(i);
        const Rgb fill = v == 1 ? good : v == 2 ? bad : play::mix(l.panel, l.line, l.dark ? 110 : 60);
        play::raised(c, l, vb.x, vb.y, vb.w, vb.h, vb.h / 2, fill, 0, false);
        kit::text(c, font(), vb.x + vb.w / 2, font().centred(16, vb.y + vb.h / 2), tr(verdict_names[v]), 16,
                  v ? Rgb{255, 255, 255} : l.muted, 0);
    }
    tile(c, save_box(), tr("Save report"), true, focused(10), saved_path_.empty() ? "report.txt" : tr("saved"), 0, 24);
    const bool end = report_scroll_ >= std::max(0, report_lines() - report_rows());
    tile(c, more_box(), tr(end && report_scroll_ ? "Top" : "More"), false, focused(12), "", 0, 20);
    // Start over clears every result: the first press asks, a second one within three seconds does it.
    const bool asking = confirm_until_ && int32_t(confirm_until_ - now()) > 0;
    tile(c, restart_box(), asking ? tr("Press again") : tr("Start over"), asking, focused(11),
         asking ? tr("clears every result") : "", 0, 20);
}

} // namespace

int main(int argc, char** argv) {
    HwTest app;
    for (int i = 1; i + 1 < argc; i++) {
        if (std::string(argv[i]) == "--page") {
            app.start_page = std::atoi(argv[i + 1]);
        }
    }
    kit::Options options;
    options.title = "Hardware test";
    options.id = "hwtest";
    return kit::run(app, options, argc, argv);
}
