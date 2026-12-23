// SPDX-License-Identifier: GPL-3.0-or-later
// rgds-appkit: a small kit for RG DS Core apps that use both panels (app.ini screens=both).
//
// An app derives from rgds::appkit::App, draws each panel on a CPU Canvas in the launcher's 640x480 layout units
// (the RG DS Plus's 1024x768 panels get the same layout at 1.6x, as sharp as the panel), and hands itself to run().
// The kit opens the two windows, reads the pad, the lower touch screen and (on a Mac) the keyboard, keeps the
// launcher's look (theme, accent, fonts, icons, toasts, haptics from the owner's own settings), saves the app's
// state on SIGTERM/SIGINT and restores it on the next start, and sleeps whenever nothing changes.
//
// The look is the launcher's own code, shared with RG DS Play's second screen:
//   play/src/ui/canvas.hpp  Canvas, Font (the baked rounded atlases), Rgb
//   play/src/ui/look.hpp    Look: theme colours from userdata/preferences.ini + ui.ini
//   play/src/ui/kit.hpp     glossy/raised pills, cards, sunken tracks, meters, icon badges, chips, rings
//   src/launcher/toast.hpp  the toast stack's timing; src/platform/haptics.hpp the motor
// See sdk/appkit/README.md.
#pragma once
#include "launcher/kinetics.hpp"
#include "ui/canvas.hpp"
#include "ui/icons.hpp"
#include "ui/kit.hpp"
#include "ui/look.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace rgds::appkit {

using play::Box;
using play::Canvas;
using play::Font;
using play::Icon;
using play::Look;
using play::Rgb;

// Both panels are laid out at 640x480. The hinge between them counts as `hinge` layout units, so motion that crosses
// from one panel to the other keeps its speed through the gap (stage coordinates: the top panel at y 0-479, the
// bottom one from 480 + hinge).
constexpr int layout_w = 640, layout_h = 480, hinge = 64;

enum class Screen {
    Top,
    Bottom
};

inline int stage_y(Screen s, int y) {
    return s == Screen::Top ? y : y + layout_h + hinge;
}

// The stage: both panels and the hinge in one coordinate space, 640 x stage_h (2026-11-30).
constexpr int stage_h = layout_h * 2 + hinge;

// The stage y of a panel's first row (0 for the top panel, 544 for the bottom one).
inline int stage_top(Screen s) {
    return stage_y(s, 0);
}

// A stage y on a panel: that panel's own y (outside 0..479 when it is not over that panel).
inline int panel_y(Screen s, int stage) {
    return stage - stage_top(s);
}

// Which panel a stage y is over (the hinge counts as the bottom panel's).
inline Screen stage_screen(int stage) {
    return stage < layout_h ? Screen::Top : Screen::Bottom;
}

// ---------------------------------------------------------------------------------------------------------------
// Input, gathered for one step.

enum class Button {
    A,
    B,
    X,
    Y,
    L,
    R,
    Start,
    Select,
    Up,
    Down,
    Left,
    Right,
    Count
};
constexpr int button_count = int(Button::Count);
const char* button_name(Button b); // "A", "L", "START"...: the key badge text

// Every button as it is, apart from the D-pad merge (2026-11-30). The first twelve are Button's; Up..Right here
// are the D-pad itself (the arrow keys on a Mac), without the stick and without repeat. L2/R2 are the triggers
// (on past half way); Guide is Home (the system closes the app soon after); VolumeUp/VolumeDown/Power are the
// system keys as SDL sees them (the system acts on them too). On a Mac: F1 L2, F2 R2, F3 L3, F4 R3, F5 Guide.
enum class PadButton {
    A,
    B,
    X,
    Y,
    L,
    R,
    Start,
    Select,
    Up,
    Down,
    Left,
    Right,
    L2,
    R2,
    L3,
    R3,
    Guide,
    VolumeUp,
    VolumeDown,
    Power,
    Count
};
constexpr int pad_button_count = int(PadButton::Count);
const char* pad_button_name(PadButton b); // "A" ... "RIGHT", "L2", "R2", "L3", "R3", "GUIDE", "VOL+", "VOL-", "POWER"

// One touch sample on the lower panel (2026-11-30): every finger, with SDL's time stamp.
struct TouchPoint {
    int64_t finger = -1; // SDL's finger id (-1: a Mac's mouse; 1, 2... the test scripts' fingers)
    double x = 0, y = 0; // the bottom panel's 640x480 layout, not rounded
    float pressure = 1;  // 0..1 as the panel reports it (1 when it reports none)
    uint32_t ms = 0;     // when SDL saw it (SDL ticks, the same clock as now())
    int phase = 0;       // 0 came down, 1 moved, 2 lifted
    // 2026-12-01: the panel it is on (the RG DS's top panel has a touchscreen too; the Plus's has none) and SDL's
    // touch device id. A finger is one (device, finger) pair: the two panels number their fingers alike.
    Screen screen = Screen::Bottom;
    int64_t device = 0;
};

// Every SDL event as the kit takes it from the queue, before it is turned into Input (App::raw_event).
struct RawEvent {
    uint32_t type = 0;              // SDL_EventType (SDL_CONTROLLERBUTTONDOWN, SDL_FINGERMOTION, SDL_KEYDOWN...)
    uint32_t ms = 0;                // SDL's time stamp
    int64_t device = 0;             // joystick instance, finger id or mouse id
    int code = 0;                   // controller button or axis, key sym, mouse button
    int value = 0;                  // axis value -32768..32767, 1/0 for down/up
    double x = 0, y = 0;            // fingers and the mouse: layout units of the panel
    float pressure = 0;             // fingers
    bool injected = false;          // from a test script (--hold, --drag...), not the hardware
    const void* sdl = nullptr;      // the SDL_Event itself, for C++ apps that include SDL.h
    Screen screen = Screen::Bottom; // 2026-12-01: fingers and the mouse: the panel they are on
};

struct Input {
    // Went down during this step. The D-pad (and the left stick, which is the D-pad) also repeats while held.
    bool pressed(Button b) const { return pressed_[int(b)]; }

    bool held(Button b) const { return held_[int(b)]; }

    bool released(Button b) const { return released_[int(b)]; }

    // True when a pad button or key was used this step (the app shows its focus ring until the next touch).
    bool buttons_used = false;

    // The lower panel's finger in its 640x480 layout (a mouse on the bottom window on a Mac). One step can carry a
    // whole quick tap: began and ended both true.
    struct Touch {
        bool down = false;  // a finger is on the panel now
        bool began = false; // it came down this step, at start_x/start_y
        bool ended = false; // it lifted this step, at x/y
        bool moved = false; // it has travelled more than `slop` since it came down
        int x = 0, y = 0;   // where it is (or lifted)
        int start_x = 0, start_y = 0;

        bool tap() const { return ended && !moved; }
    } touch;

    static constexpr int slop = 18;

    // Characters typed on a desktop keyboard: digits and symbols as typed, '\b' Backspace, '\x7f' Delete.
    // Letters a/b/x/y and arrows are buttons instead (see README).
    std::string typed;

    bool any() const {
        if (buttons_used || touch.began || touch.ended || (touch.down && touch.moved) || !typed.empty()) {
            return true;
        }
        if (top_touch.began || top_touch.ended || (top_touch.down && top_touch.moved)) {
            return true;
        }
        for (int i = 0; i < button_count; i++) {
            if (pressed_[i] || released_[i]) {
                return true;
            }
        }
        return false;
    }

    bool pressed_[button_count] = {}, held_[button_count] = {}, released_[button_count] = {};

    // ---- 2026-11-30: every button, the sticks, every finger ----------------------------------------------------
    bool pad_pressed(PadButton b) const { return pad_pressed_[int(b)]; }

    bool pad_held(PadButton b) const { return pad_held_[int(b)]; }

    bool pad_released(PadButton b) const { return pad_released_[int(b)]; }

    // The sticks as they are, -1..1 (right and down positive), no dead zone; the triggers 0..1. The left stick
    // still also moves the D-pad Buttons as before.
    double stick_x = 0, stick_y = 0, right_x = 0, right_y = 0, trigger_l = 0, trigger_r = 0;
    // Every finger on the lower panel now (in the order they came down), and every touch sample this step in
    // order, lifts included. `touch` above stays the first finger only.
    std::vector<TouchPoint> fingers, touches;

    // ---- 2026-12-01: the top panel's touchscreen (the RG DS; App::has_top_touch() says whether there is one) ----
    // The same as touch/fingers/touches above, for the top panel in its own 640x480 layout. On a Mac the mouse on the
    // top window is this finger. The bottom panel's fields never carry a top-panel finger.
    Touch top_touch;
    std::vector<TouchPoint> top_fingers, top_touches;

    // now() at this step (2026-12-22): for what repeats while held (the keyboard's Backspace). The kit wakes an idle
    // app often enough for that while a finger or a button is down.
    uint32_t ms = 0;

    bool pad_pressed_[pad_button_count] = {}, pad_held_[pad_button_count] = {}, pad_released_[pad_button_count] = {};
};

// ---------------------------------------------------------------------------------------------------------------
// The app's saved state: key=value lines in $RGDS_APP_DATA/state.ini (backslash escapes for newlines).

class Store {
public:
    bool has(const std::string& key) const { return values.count(key) != 0; }

    std::string get(const std::string& key, const std::string& fallback = "") const;
    double number(const std::string& key, double fallback = 0) const;
    long integer(const std::string& key, long fallback = 0) const;

    void set(const std::string& key, const std::string& value) { values[key] = value; }

    void set(const std::string& key, const char* value) { values[key] = value; }

    void set(const std::string& key, double value);

    void set(const std::string& key, long value) { values[key] = std::to_string(value); }

    void set(const std::string& key, int value) { values[key] = std::to_string(value); }

    void set(const std::string& key, bool value) { values[key] = value ? "1" : "0"; }

    // A list as key.count and key.0, key.1...
    std::vector<std::string> list(const std::string& key) const;
    void set_list(const std::string& key, const std::vector<std::string>& items);

    void clear() { values.clear(); }

    // False when missing or unreadable (the store is then empty). A missing or empty file falls back to the copy
    // write() kept as path + ".bak" (2026-12-01).
    bool read(const std::string& path);
    // Atomically and durably: a temporary file, flushed to the card (fsync), the old file kept as path + ".bak", the
    // new one renamed in, the folder flushed.
    bool write(const std::string& path) const;

    void erase(const std::string& key) { values.erase(key); }

    std::map<std::string, std::string> values;
};

// Writes `text` to `path` the way Store::write does (2026-12-01): a temporary file flushed to the card, the old one
// kept as path + ".bak", renamed in, the folder flushed. For an app's other files in data_dir().
bool write_durably(const std::string& path, const std::string& text);

// ---------------------------------------------------------------------------------------------------------------
// Cross-screen motion. A flight carries something from a box on one panel to a box on the other (or the same one)
// in one continuous move through the hinge: the kit draws it on both panels every frame, each showing the part
// that is over it, and calls `landed` when it arrives. With Animations off it lands at once and is never drawn.

struct Flight {
    Screen from_screen = Screen::Bottom;
    Box from;
    Screen to_screen = Screen::Top;
    Box to;
    double seconds = .42;
    double arc = 40; // how far the path bows sideways (layout units, + to the right)
    // Draws the flying thing at `at` (that panel's own coordinates) on `canvas`; t runs 0..1.
    std::function<void(Canvas& canvas, const Box& at, double t)> draw;
    std::function<void()> landed;
    // 2026-11-30: a steady speed from start to end (no ease in and out); `t` given to draw is then the distance
    // travelled. Set arc = 0 for a straight line.
    bool linear = false;
};

// ---------------------------------------------------------------------------------------------------------------
// Drawing helpers in the launcher's look (on top of play::kit).

// A key badge as the launcher's hints draw it (accent pill, the key's name on it); returns its width.
int key_badge(Canvas& out, const Look& look, const Font& font, int x, int cy, const std::string& key);

struct Hint {
    std::string keys; // "A", "L R", "START"
    std::string text; // already translated, or empty
};

// A row of hints; align -1 left from x, 0 centred on x, 1 right to x. Returns the width.
int key_hints(Canvas& out, const Look& look, const Font& font, int x, int cy, const std::vector<Hint>& hints,
              int align = 0, int size = 16);
// An anti-aliased line `thickness` layout units wide (in the panel's own pixels, so it is sharp on the Plus too).
void line(Canvas& out, double x0, double y0, double x1, double y1, double thickness, Rgb c, int alpha = 255);
// A polyline (graphs); points in layout units. Breaks where a point is NaN.
void polyline(Canvas& out, const std::vector<double>& xs, const std::vector<double>& ys, double thickness, Rgb c,
              int alpha = 255);
// Text with its width: draw at baseline y, aligned -1 left, 0 centre, 1 right. Returns the width.
int text(Canvas& out, const Font& font, int x, int baseline, const std::string& s, int size, Rgb ink, int align = -1,
         int alpha = 255);
// The ease the launcher's motions use.
double ease_out(double t);
double ease_in_out(double t);
// Moves `value` towards `target` with time constant `tau` seconds; true while it still moves.
bool approach(double& value, double target, double dt, double tau = .07, double settle = .25);

// ---------------------------------------------------------------------------------------------------------------
// Sound (2026-11-30). Fixed format: 48000 Hz; a Sound is float samples -1..1, mono or interleaved stereo. The kit
// mixes up to `audio_voices` sounds into one 16-bit stereo stream and the microphone comes back as mono floats at
// the same rate. The output device is opened on the first sound and closed `audio_idle_ms` after the last one
// ends, so the speaker amplifiers switch off while the app is quiet (they stay powered while a stream is open).

constexpr int audio_rate = 48000, audio_voices = 8, audio_idle_ms = 1500;

struct Sound {
    std::vector<float> samples; // interleaved when channels == 2
    int channels = 1;

    double seconds() const { return channels > 0 ? double(samples.size()) / channels / audio_rate : 0; }
};

enum class Wave {
    Sine,
    Square,
    Triangle,
    Saw,
    Noise
};
// A tone of `seconds` at `hz` (sweeping to `to_hz` on a log scale when it is above 0), faded in and out over 8 ms
// so it starts and stops without a click. Mono.
Sound make_tone(double hz, double seconds, double level = .3, double to_hz = 0, Wave wave = Wave::Sine);
// A WAV file (8/16/24/32-bit PCM or 32-bit float, mono or stereo, any rate: resampled to 48000). Empty when it
// cannot be read.
Sound load_wav(const std::string& path);
// Level of samples in dB full scale: root mean square, and the peak (-120 for silence).
double rms_db(const std::vector<float>& samples);
double peak_db(const std::vector<float>& samples);

// ---------------------------------------------------------------------------------------------------------------
// The launcher's on-screen keyboard (2026-11-30): the same keys (src/launcher/keyboard.hpp's layout, à/é accents
// layer, Shift and Caps) in the same style on the lower panel, the D-pad and A, or touch. A Mac keyboard types
// straight in (see App::text_input).
//
//   Pad: D-pad moves, A presses the key, B cancels, START is Done, X deletes back, Y Shift, L/R move the cursor.

class Keyboard {
public:
    enum Result {
        None = 0,
        Moved = 1,
        Typed = 2,
        Done = 3,
        Cancelled = 4
    };

    std::string text;
    int cursor = 0;         // a byte offset in text, on a character boundary
    bool multiline = false; // Enter types a new line (the Done key still finishes)
    bool search = false;    // the finishing key says Search instead of Done
    int top = 186;          // the first row's y on the lower panel (the launcher's, under a field)
    int max_bytes = 0;      // 0: no limit

    // One step's input. Returns a Result: redraw on anything but None (haptic(Haptic::Key) on Typed is the
    // launcher's feel). Touch is taken only on the keys; a touch elsewhere is left to the app.
    int update(const Input& in);
    // The keys, as the launcher draws them (the pad's focus shows until the next touch).
    void draw(Canvas& out, const Look& look, const Font& font) const;
    // A one-line text field in the launcher's look (accent edge, the text at 24, the cursor), scrolled so the
    // cursor shows; `placeholder` in muted ink while empty. Multi-line text shows its last line.
    void draw_field(Canvas& out, const Look& look, const Font& font, const Box& box,
                    const std::string& placeholder = "") const;
    // The keys' extent on the lower panel (the backing included).
    Box bounds() const;
    bool hit(int x, int y) const; // over a key

    void set_text(const std::string& value); // the cursor goes to the end
    void insert(const std::string& s);
    void backspace();
    void erase_forward();
    void move_cursor(int characters);

    void clear() { set_text(""); }

    // The layer state, for apps that draw their own hints.
    bool shift() const { return layer_ == 1; }

    bool caps() const { return caps_; }

    bool accents() const { return accents_; }

    bool focus_visible() const { return show_focus_; }

private:
    int apply(int row, int col);
    int touch_key(int phase, int64_t finger, int x, int y, uint32_t ms);
    bool repeats(int row, int col) const;
    int64_t down_finger_ = -1;
    uint32_t repeat_at_ = 0, erase_at_ = 0;
    bool repeated_ = false;
    int layer_ = 0, row_ = 1, col_ = 1, down_row_ = -1, down_col_ = -1, touch_x_ = -1, touch_y_ = -1;
    bool caps_ = false, accents_ = false, show_focus_ = false, touch_down_ = false;
};

// ---------------------------------------------------------------------------------------------------------------
// List motion, the launcher's (src/launcher/kinetics.hpp, 2026-11-30): a scroll that follows the finger, coasts
// after a flick, gives like a rubber band past the ends and glides when the D-pad moves the focus.
//
//   Scroller list; list.max = rows * row_h - visible_h;
//   update: list.touch(in, now()); if (list.step(now())) animate(), redraw();   ...a key: list.to(y, now(), animations())
//   draw:   row i at y = top + i * row_h - list.offset()

class Scroller {
public:
    int scroll = 0; // the logical scroll, always within min..max (what a selection or a save uses)
    int min = 0, max = 0;
    // The lower panel's finger, vertically; true while the finger drags the list (not a tap: leave those to the
    // app). Call it every step, before step().
    bool touch(const Input& in, uint32_t now);
    // A key moved the focus: glide to `target` (clamped), at once with animations off.
    void to(int target, uint32_t now, bool animations = true);
    // Advances a coast, a bounce or a glide; true while it still moves (keep calling animate()).
    bool step(uint32_t now);
    // What to draw with: the scroll plus the rubber band and glide (can be outside min..max for a moment).
    double offset() const;
    bool moving() const;

    bool dragging() const { return dragging_; }

    void stop();

private:
    rgds::ScrollMotion motion_;
    bool dragging_ = false, tracking_ = false;
    int start_scroll_ = 0;
};

// ---------------------------------------------------------------------------------------------------------------
// The app.

class Runtime;

class App {
public:
    virtual ~App() = default;

    // Restore what save() wrote last time (an empty store on a first start).
    virtual void load(const Store&) {}

    // Called on SIGTERM/SIGINT (Home closing a two-screen app sends SIGTERM), on quit and after save_soon(). The
    // store handed in holds what state.ini had (the file is merged, not replaced: a key the app stops setting stays
    // until it calls Store::clear() or erases it). Flights in the air land before the final save only.
    virtual void save(Store&) const {}

    // Once per step: after input arrives, while animate() was asked for, and when a timer wakes the kit.
    virtual void update(const Input&, double /*dt*/) {}

    virtual void draw_top(Canvas&) {}

    virtual void draw_bottom(Canvas&) {}

    // 2026-11-30. The stage: called after draw_top and after draw_bottom (under flights and toasts), once for each
    // panel drawn, to draw one picture across both panels and the hinge. Draw at stage coordinates minus `top`
    // (the stage y of this canvas's first row: 0 on the top panel, stage_top(Screen::Bottom) on the lower one);
    // what falls outside the canvas is clipped. Call redraw() when it changes.
    virtual void draw_stage(Canvas&, Screen, int /*top*/) {}

    // Every SDL event before the kit turns it into Input (test scripts' injected ones too).
    virtual void raw_event(const RawEvent&) {}

    // A sound from play_sound/play_tone finished (or was stopped or cut by a newer one).
    virtual void sound_finished(int /*voice*/) {}

    // Kit services, for use inside the callbacks.
    const Look& look() const;

    // Use the same box in touch, drawing and any flight endpoints.
    Box world_box(Box classic, Box glass, Box paper) const {
        const auto material = look().material;
        return material == Look::Material::Glass ? glass : material == Look::Material::Paper ? paper : classic;
    }

    const Font& font() const;
    // Draw a panel again at the end of this step (both when none is named). Nothing is drawn otherwise.
    void redraw();
    void redraw(Screen s);
    // Keep stepping at the frame rate for one more step (call it every update while something moves).
    void animate();
    // Step again in about `ms` (a clock that ticks, a long press) without spinning meanwhile.
    void wake_in(int ms);
    // 2026-12-07: wake the idle kit when `fd` (a pipe, a socket, a pseudo-terminal) has something to read, so update()
    // can drain it at once instead of polling with wake_in(). The kit only waits on it, never reads it. unwatch_fd
    // before closing it. On a Mac (or without the handheld's input descriptors) the kit looks every 8 ms instead.
    void watch_fd(int fd);
    void unwatch_fd(int fd);
    // Save within two seconds (debounced), so a power cut loses little.
    void save_soon();
    void quit();
    // A toast on the bottom panel, the launcher's way; the look follows the words unless given.
    void toast(const std::string& text);
    void toast(const std::string& text, int severity); // 0 info, 1 success, 2 warning, 3 error
    // A haptic cue from the launcher's pattern table, at the owner's Menu haptics strength (off when off).
    // The rest of the table were added 2026-11-30 (after Hold, so the first seven keep their numbers).
    enum class Haptic {
        Tick,
        Key,
        Select,
        Back,
        Error,
        Edge,
        Hold,
        Open,
        On,
        Off,
        Favourite,
        Unfavourite,
        Launch,
        Resume,
        Save,
        Load,
        Detent,
        LidClose,
        Unlock,
        Notify,
        Count
    };
    void haptic(Haptic which);
    // At `strength` 1-100 instead of the owner's (0: the owner's). Still nothing when Menu haptics is off.
    void haptic(Haptic which, int strength);
    static const char* haptic_label(Haptic which); // the launcher's name: "Browse", "Keyboard", "End of a list"...
    // Held rumble as games use it: the motor at `level` (0-1, scaled by the owner's Game rumble strength; nothing
    // when Game rumble is off) until rumble(0). The kit keeps it going while the app sleeps and stops it on quit.
    void rumble(double level);
    bool rumbling() const;

    // ---- 2026-11-30 -------------------------------------------------------------------------------------------
    // Sound (see Sound above). A voice id (1, 2...), or 0 when no sound device could be opened (audio_error()).
    // pan -1 left .. 1 right. The oldest voice is cut when all audio_voices play.
    int play_sound(const Sound& sound, double volume = 1, double pan = 0, bool loop = false);
    int play_tone(double hz, double seconds, double volume = .3, double pan = 0);
    void stop_sound(int voice);
    void stop_sounds();
    void set_sound_volume(int voice, double volume, double pan = 0);
    bool sound_playing(int voice) const;
    int sounds_playing() const;
    // The output device is held now (it closes audio_idle_ms after the last sound). Since 2026-12-01 the device opens
    // on a worker thread: play_sound() returns at once and the sound starts when the device is up; when it cannot
    // be opened the voice ends (sound_finished) and audio_error() says why.
    bool audio_open() const;
    // The microphone: mono floats at audio_rate. start_recording() false when there is none or it cannot open.
    bool start_recording();
    void stop_recording(); // closes the capture device at once
    bool recording() const;
    std::vector<float> take_recording(); // what came in since the last take (at most the last 60 s)
    double recording_level() const;      // dBFS (RMS) of the newest ~20 ms, -120 when quiet or off
    double recording_peak() const;       // dBFS peak since start_recording()
    std::string audio_error() const;     // also set when a device that was being opened could not be (2026-12-01)
    std::string audio_driver() const;    // SDL's audio driver once a device was opened ("alsa", "coreaudio"...)

    // Present times (for sync tests): when each panel's last frame was handed to the display, on clock_ms()'s
    // clock, and how many it has had. A panel that is not shown counts nothing.
    double presented_ms(Screen s) const;
    uint64_t presents(Screen s) const;
    double clock_ms() const; // a steady clock in ms with fractions, from the kit's start (real time, also in tests)

    // A Mac keyboard types into `Input::typed` all its letters (a, b, x, y, q, w too) and Return as '\n' while
    // this is on; arrows stay the D-pad, Escape still quits. Off by default.
    void text_input(bool on);

    // The launcher's translation of `english` in the owner's language (Settings > System, from ui.ini), from
    // assets/locales/<language>.tsv; the app's own locales/<language>.tsv (beside its program) first. Unknown
    // words stay English. RGDS_APPKIT_LANGUAGE=de-DE forces a language (previews, tests).
    std::string tr(const std::string& english) const;
    const std::string& language() const;

    // 2026-12-01: whether this handheld has a touchscreen on the top panel (the RG DS: yes; the Plus: no; a Mac and
    // the tests: yes, the mouse on the top window or the scripts' --top-* options).
    bool has_top_touch() const;

    void fly(Flight flight);
    bool flying() const;
    // Milliseconds since the kit started (SDL ticks).
    uint32_t now() const;
    const std::string& data_dir() const;
    // In save(): true for the last one (Home, quit), false for a periodic save_soon() (2026-12-22). What is slow to
    // write (a picture) can wait for the last one when the app keeps it itself meanwhile.
    bool closing() const;

    bool animations() const { return look().animations; }

private:
    friend class Runtime;
    Runtime* kit_ = nullptr;
};

struct Options {
    std::string title = "RG DS app";
    std::string id = "app"; // the data folder's name when RGDS_APP_DATA is not set
};

// Runs the app until it quits or is told to. Understands, for tests and screenshots:
//   --frames N     step N times (drawing both panels every step) then save and exit
//   --shot PREFIX  after the last step write PREFIX-top.png and PREFIX-bottom.png
//   --shot-step N  also PREFIX-step-top.png / -step-bottom.png as drawn at step N (motion half way)
//   --press KEYS   feed buttons, one a step: "A A Down Start" (button names as button_name())
//   --tap X,Y      feed a tap on the bottom panel (repeatable, in order with --press, one a step)
// 2026-11-30, in order with the above (each takes as many steps as it says):
//   --hold NAME[,STEPS]          a button held STEPS steps (30), then let go; any pad_button_name(): A, L2, GUIDE...
//   --chord NAME+NAME[,STEPS]    buttons down together for STEPS steps (1), then up together
//   --drag X0,Y0,X1,Y1[,STEPS]   a finger down at X0,Y0, moved to X1,Y1 over STEPS steps (10), lifted
//   --touch-hold X,Y[,STEPS]     a finger held still STEPS steps (40: a long press), lifted
//   --fingers "X,Y X,Y"[,STEPS]  several fingers down together for STEPS steps (10), lifted
//   --pinch CX,CY,FROM,TO[,STEPS] two fingers FROM apart (sideways, around CX,CY) moved to TO apart
//   --stick X,Y[,STEPS]          the left stick at X,Y (-1..1) for STEPS steps (10), then centred
//   --wait STEPS                 nothing for STEPS steps
// 2026-12-01:
//   --top-tap X,Y, --top-drag X0,Y0,X1,Y1[,STEPS], --top-touch-hold X,Y[,STEPS], --top-fingers "X,Y ..."[,STEPS]
//                                the same on the top panel's touchscreen
//   --down NAME[+NAME]           buttons go down and stay down          --unplug   the pad is pulled out
// Returns the process exit status.
int run(App& app, const Options& options, int argc, char** argv);

// The running app's tr() (English when no app runs), for code outside the App class.
std::string tr(const std::string& english);

using rgds::FingerSpeed;
using rgds::PageDrag;
using rgds::ScrollMotion;

} // namespace rgds::appkit
