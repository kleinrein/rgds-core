# rgds-appkit

## What's new (2026-12-22)

- **`kit::Keyboard`** follows every finger: with two thumbs overlapping, the second key no longer gets lost. Backspace,
  Delete and the arrows repeat while held, and so does X on the pad.
- **Failed saves are said**: when `state.ini` cannot be written, the kit shows "Could not save" once and tries again
  every 10 s. Files an app writes itself are still its own to check.
- **`closing()`** is true in the last `save()` (Home, quit) and false in a periodic one, so slow files can wait for it.
- **`in.ms`** is `now()` at the step. `dt` is capped at 0.1 s, so measure time with `now()`, never by adding up `dt`.
- D-pad repeats set `buttons_used`, and `unwatch_fd()` is safe in an app's destructor.

## What's new (2026-12-07)

- **Descriptors wake the app**: `watch_fd(fd)` / `unwatch_fd(fd)`. An idle app sleeps until input, a timer, or a
  watched pipe, socket or pseudo-terminal has something to read; `update()` then drains it. The kit only waits on it.
  On the handheld it is polled with the input devices (`InputWake::extra` in `src/platform/event_wait.hpp`); on a Mac
  the kit looks every 8 ms while one is watched. First user: the Terminal app.

## What's new (2026-12-01)

Additive again: old code builds and behaves as before, apart from the fixes.

- **The top panel's touchscreen** (the RG DS has one; the Plus does not): `in.top_touch`, `in.top_fingers`,
  `in.top_touches` and `has_top_touch()`. `TouchPoint` gained `screen` and `device` (SDL's touch device), and a finger
  is now a (device, finger) pair. The bottom panel's `touch`/`fingers`/`touches` carry only the bottom panel: SDL
  reads both touchscreens, and a touch on the top panel used to land on the bottom layout. The bottom panel is the
  device `RGDS_TOUCH_DEV` names (SDL's touch id is its descriptor, `/proc/self/fd/<id>`), without it the RG DS's i2c
  buses decide. On a Mac the mouse on the top window is the top finger; tests have `--top-tap`, `--top-drag`,
  `--top-touch-hold` and `--top-fingers`.
- **Pads come and go**: a removed pad is closed and everything it held is released (a pad pulled out with the D-pad
  down repeated it for ever); pads are kept by instance id; the idle wait follows new ones. Tests: `--down NAME`
  (stays down) and `--unplug`.
- **Sound opens off the UI thread**: `play_sound()` returns at once and the voice starts when the device is up. A
  device that cannot be opened ends the voice (`sound_finished`) and sets `audio_error()`. Recording no longer lists
  devices first.
- **Durable state**: `state.ini` is flushed to the card before it replaces the old one, the old one stays as
  `state.ini.bak` and is read when `state.ini` is missing or empty. `kit::write_durably(path, text)` does the same for
  an app's other files. `Store::erase(key)`. The store `save()` gets is merged with the file: a key an app stops
  setting stays until it erases it.
- **Flights** land before the final save only; a `save_soon()` save leaves them in the air.
- **Idle**: on the handheld an idle app wakes every 2 s instead of every 250 ms (Home's SIGTERM interrupts the wait).
  Frames are never presented faster than 60 Hz (fast touch input drew at its own rate). Toasts glide by the time
  that passed.
- **Start-up**: `RGDS_APPKIT_PROFILE=1` prints the launcher's `rgds-launch-profile` JSON (milestones from
  `arguments-ready` to `first-present`) on stderr. `preferences.ini`, the fonts' folder and the launcher's catalogue
  are each read once; the font atlases are read on first use, each file in one read (a panel needs five of the ten).
- **Displays**: without the lease's display numbers the kit names the top panel's connector (`SDL_KMSDRM_FIRST=DSI-2`)
  so SDL's own order does not swap the panels.

## What's new (2026-11-30)

All additive: nothing was renamed or changed, old code builds as it did.

- **Every button**: `kit::PadButton` (A ... Right, `L2`, `R2`, `L3`, `R3`, `Guide`, `VolumeUp`, `VolumeDown`, `Power`)
  with `in.pad_pressed/pad_held/pad_released(PadButton)` and `pad_button_name()`. The D-pad entries are the D-pad
  alone (no stick merge, no repeat). On a Mac F1-F4 = L2/R2/L3/R3, F5 = Guide.
- **Sticks raw**: `in.stick_x`, `in.stick_y`, `in.right_x`, `in.right_y` (-1..1), `in.trigger_l`, `in.trigger_r` (0..1).
- **Multi-touch**: `in.fingers` (every finger down now) and `in.touches` (every sample this step, in order), each a
  `kit::TouchPoint {finger, x, y, pressure, ms, phase}`. `in.touch` is unchanged (the first finger).
- **Raw event hook**: `virtual void raw_event(const kit::RawEvent&)` (type, ms, device, code, value, x, y, pressure,
  injected, and the `SDL_Event` itself).
- **Sound**: `play_sound(Sound, volume, pan, loop)`, `play_tone(hz, seconds, volume, pan)`, `stop_sound`,
  `stop_sounds`, `set_sound_volume`, `sound_playing`, `sounds_playing`, `audio_open`, `virtual sound_finished(voice)`;
  `kit::Sound {samples, channels}`, `kit::make_tone(hz, seconds, level, to_hz, Wave)`, `kit::load_wav(path)`;
  the microphone: `start_recording`, `stop_recording`, `recording`, `take_recording`, `recording_level`,
  `recording_peak`; `audio_error`, `audio_driver`, `kit::rms_db`, `kit::peak_db`. Fixed 48000 Hz; the device opens
  on the first sound and closes `kit::audio_idle_ms` (1.5 s) after the last, so the speaker amps switch off.
- **Haptics**: `App::Haptic` now has the launcher's whole table (Open, On, Off, Favourite, Unfavourite, Launch,
  Resume, Save, Load, Detent, LidClose, Unlock, Notify after Hold), `haptic(which, strength)`, `haptic_label(which)`,
  held `rumble(level)` / `rumble(0)`, `rumbling()`.
- **Flights**: `Flight::linear`; **the stage**: `virtual void draw_stage(Canvas&, Screen, int top)` draws one picture
  across both panels and the hinge; `kit::stage_h`, `stage_top(screen)`, `panel_y(screen, stage_y)`,
  `stage_screen(stage_y)`.
- **Test scripts**: `--hold NAME[,STEPS]`, `--chord L+R[,STEPS]`, `--drag X0,Y0,X1,Y1[,STEPS]`,
  `--touch-hold X,Y[,STEPS]`, `--fingers "X,Y X,Y"[,STEPS]`, `--pinch CX,CY,FROM,TO[,STEPS]`, `--stick X,Y[,STEPS]`,
  `--wait STEPS`; `--press` also takes the new names (L2, GUIDE...). `--press`/`--tap` work as before.
- **Present times**: `presented_ms(screen)`, `presents(screen)`, `clock_ms()`.
- **Keyboard**: `kit::Keyboard` (the launcher's keys and look on the lower panel, pad and touch): `update(in)` returns
  `Keyboard::None/Moved/Typed/Done/Cancelled`, `draw`, `draw_field`, `text`, `cursor`, `multiline`, `search`,
  `max_bytes`, `set_text`, `insert`, `backspace`, `move_cursor`; `text_input(true)` lets a Mac keyboard type every
  letter.
- **List motion**: `kit::Scroller` (`touch`, `to`, `step`, `offset`, `scroll`, `min`, `max`) on the launcher's
  `ScrollMotion`; `kit::ScrollMotion`, `kit::FingerSpeed`, `kit::PageDrag` are the launcher's own.
- **Translations**: `tr("English")` (a member of App, and `kit::tr` outside it) and `language()`: the launcher's
  `assets/locales/<language>.tsv` in the owner's language (ui.ini), the app's own `locales/<language>.tsv` first
  (put it in `apps/<id>/locales/`; the build copies it beside the program). `RGDS_APPKIT_LANGUAGE=de-DE` forces one.

A small C++17 kit for RG DS Core apps that use both panels (`screens=both` in `app.ini`). It draws in the
launcher's look with the launcher's own code, so an app built on it looks native without copying the launcher:

| From | What |
| --- | --- |
| `play/src/ui/canvas.hpp` | `Canvas` (a CPU picture laid out at 640x480, stored at the panel's own size), `Font` (the baked rounded atlases, Pixel classic dots), `Rgb` |
| `play/src/ui/look.hpp` | `Look`: theme colours, accent, high contrast, typeface, icon style, Animations, language from the owner's `preferences.ini` + `ui.ini` |
| `play/src/ui/kit.hpp` | `backdrop`, `glossy`/`raised` pills, `card`, `sunken`, `meter`, `icon`/`icon_badge`, `chip`, `ring`, `disc` |
| `src/launcher/toast.hpp` | the toast stack (drawn by the kit on the bottom panel) |
| `src/platform/haptics.hpp` | the motor, at the owner's Menu haptics strength |
| `src/platform/event_wait.hpp` | the idle wait that sleeps in `poll(2)` on the device's input devices |
| `src/launcher/keyboard.hpp` | the on-screen keyboard's keys (`kit::Keyboard` draws them as `keyboard_screen.hpp` does) |
| `src/launcher/kinetics.hpp` | list motion: flick, coast, rubber band, glide (`kit::Scroller`) |
| `assets/locales/*.tsv` | the launcher's translations (`tr()`) |

The kit's own code is `include/rgds/appkit.hpp`, `src/appkit.cpp` and `src/keyboard.cpp`; `tests/probe.cpp` is the
test app `tests/test_appkit.py` drives.

## An app

```cpp
#include "rgds/appkit.hpp"
namespace kit = rgds::appkit;

class Hello : public kit::App {
    int count = 0;
    void load(const kit::Store& s) override { count = int(s.integer("count")); }
    void save(kit::Store& s) const override { s.set("count", count); }
    void update(const kit::Input& in, double) override {
        if (in.pressed(kit::Button::A) || in.touch.tap()) {
            count++;
            haptic(Haptic::Key);
            save_soon();
            redraw(); // nothing is drawn unless asked
        }
    }
    void draw_top(kit::Canvas& c) override {
        c.fill(look().background);
        kit::text(c, font(), 320, 260, std::to_string(count), 36, look().ink, 0);
    }
    void draw_bottom(kit::Canvas& c) override {
        play::backdrop(c, look());
        play::raised(c, look(), 220, 200, 200, 80, 14, look().accent);
        kit::key_hints(c, look(), font(), 320, 460, {{"A", "Count"}});
    }
};

int main(int argc, char** argv) {
    Hello app;
    return kit::run(app, {"Hello", "hello"}, argc, argv);
}
```

- **Both panels are 640x480 layout units.** On the RG DS Plus (1024x768) the same layout is drawn at 1.6x, sharp.
  Text only at the baked sizes 16, 20, 24, 28, 36 (`play::kit::small` ... `number`). Keep touch targets 48 or more.
- **Input** (`kit::Input`, one per step): `pressed`/`held`/`released` for A, B, X, Y, L, R, START, SELECT and the
  D-pad (the left stick is the D-pad; the D-pad repeats while held), `touch` for the bottom panel's finger in its own
  layout (`began`, `moved`, `ended`, `tap()`), `typed` for a desktop keyboard. Home is the system's: it closes a
  two-screen app with SIGTERM.
- **Every button, the sticks, every finger**: `pad_pressed/pad_held/pad_released(PadButton)` for all of them (L2/R2
  are the triggers past half way), `stick_x/stick_y/right_x/right_y` -1..1 and `trigger_l/trigger_r` 0..1 as they are,
  `fingers` and `touches` (`TouchPoint`: SDL's finger id, x/y in layout units, pressure, SDL's ms time stamp, phase 0
  down / 1 move / 2 up). Tests' fingers are 1, 2...; a Mac's mouse is -1. `raw_event(const RawEvent&)` sees every SDL
  event before the kit does.
- **Drawing happens only when asked**: `redraw()` / `redraw(Screen::Top)`. While something moves call `animate()` in
  every `update`, and the kit steps at 60 Hz; otherwise it sleeps until input (0% CPU when idle). `wake_in(ms)` for a
  clock. Respect `animations()` (Animations off in Settings): jump to the end instead.
- **State**: `save(Store&)` runs on SIGTERM/SIGINT, on quit and two seconds after `save_soon()`; `load(const Store&)`
  on start. The store is `key=value` in `$RGDS_APP_DATA/state.ini`, written atomically. Anything else the app keeps
  goes in `data_dir()` too, never in the app's own folder (an update replaces it).
- **Toasts** `toast("Saved")` (the look follows the words, or pass 0 info, 1 success, 2 warning, 3 error),
  **haptics** `haptic(Haptic::Key)`: the launcher's 20 patterns at the owner's Menu haptics strength, or
  `haptic(which, 1-100)` at your own (Menu haptics off still wins). `rumble(level)` holds the motor as a game's
  rumble does (the owner's Game rumble strength) until `rumble(0)`; the kit re-arms it while the app sleeps.
- **Sound**: 48000 Hz, floats -1..1, mono or interleaved stereo (`kit::Sound`). `play_tone(440, .2)` or
  `play_sound(kit::load_wav(path), volume, pan, loop)` return a voice id; up to 8 voices are mixed into one 16-bit
  stereo stream (the oldest is cut). `sound_finished(voice)` is called when one ends. The output device opens on the
  first sound and closes 1.5 s after the last one: a held stream keeps the RG DS speaker amplifiers powered (and
  hissing at low volume), so never keep a silent loop playing. The microphone: `start_recording()`, then
  `take_recording()` each step (mono floats) and `recording_level()` (dBFS RMS of the newest block) for a meter;
  `stop_recording()` closes it at once.
- **Across the hinge**: `fly(Flight{...})` carries something from a box on one panel to a box on the other in one
  continuous move (the gap counts as `kit::hinge` units, so the speed holds through it). The kit draws it on both
  panels each frame through the flight's `draw(canvas, box, t)` and calls `landed()` at the end; with Animations off
  it lands at once. `stage_y(screen, y)` gives the shared coordinate. `linear = true` moves at a steady speed.
- **The stage**: `draw_stage(canvas, screen, top)` is called after `draw_top` and after `draw_bottom` (under flights and
  toasts) to draw one picture over both panels: draw at a stage y minus `top`. The stage is 640 x `stage_h` (1024):
  the top panel 0-479, the hinge 480-543, the lower panel 544-1023.
- **Typing**: `kit::Keyboard` is the launcher's keyboard (same keys, accents layer, Shift/Caps, the same key look) on
  the lower panel. Call `update(in)` each step while it shows (redraw on any result but `None`; `Done`/`Cancelled`
  end it) and `draw(c, look(), font())`; `draw_field(c, look(), font(), box, placeholder)` draws the launcher's
  text field. Pad: D-pad + A, B cancel, START done, X delete, Y shift, L/R cursor. `multiline = true` makes Enter a
  new line. On a Mac call `text_input(true)` while it shows so every letter types.
- **Lists**: `kit::Scroller` gives a list the launcher's touch feel: `list.touch(in, now())` and
  `if (list.step(now())) animate();` every step, `list.to(y, now(), animations())` when a key moves the focus, draw
  at `y - list.offset()`. `touch()` is true while the finger drags (so a lift then is no tap).
- **Translations**: `tr("Cancel")` gives the launcher's word in the owner's language; add your own strings in
  `apps/<id>/locales/<language>.tsv` (English, a tab, the translation), which win over the launcher's.
- **Sync tests**: `presented_ms(screen)` / `presents(screen)` say when each panel's last frame went to the display.
- **Helpers**: `key_badge`, `key_hints` (the launcher's key hints), `line`/`polyline` (anti-aliased, panel-sharp),
  `text` (aligned), `ease_out`, `ease_in_out`, `approach`.

The public surface is plain values, simple structs, virtuals and `std::function` callbacks, so a scripting layer
(the Lua runtime planned in docs/ROADMAP.md) can bind it one to one.

## Where it runs

| | Display | Input |
| --- | --- | --- |
| RG DS OS (`screens=both`) | `SDL_VIDEODRIVER=kmsdrm`, one fullscreen window per panel: `RGDS_APP_TOP_DISPLAY` / `RGDS_APP_BOTTOM_DISPLAY` (SDL display indexes, default 0 and 1), `RGDS_PANEL_WIDTH/HEIGHT` | the pad through `SDL_GAMECONTROLLERCONFIG`; every SDL finger is the bottom touch panel |
| A Mac (the simulator) | two windows stacked like the open handheld (side by side on a short screen) | the mouse on the lower window is the finger; arrows = D-pad, A B X Y keys, Q/W = L/R, Return = START, Tab = SELECT, Escape = Home (save and quit) |
| Tests (`SDL_VIDEODRIVER=dummy`) | nothing shown | `--press`/`--tap` scripts |

SDL is loaded at run time (`RGDS_SDL_LIBRARY` overrides the path), so a device build needs only SDL's headers.
Fonts come from `RGDS_FONT_DIR`, `$RGDS_APP/assets/fonts` (the launcher passes `RGDS_APP`), `fonts/` beside the
program, or an `assets/fonts` above it (a build inside this repository); without them the Pixel classic dots are
used. The look and language come from the active profile's `preferences.ini` (`$RGDS_PLAYER_DATA`, else `$RGDS_DATA`), light when there is none;
`RGDS_APPKIT_THEME=dark|light` forces one for previews.

Run options every kit app understands:

```
--frames N       step N times (both panels drawn each step, a fixed 16 ms clock), then save and exit
--press "A A DOWN START"   one button a step       --tap 320,200   a tap on the bottom panel
--shot PREFIX    write PREFIX-top.png and PREFIX-bottom.png at the end   --shot-step N   and at step N
--hold A,30                      a button held 30 steps (any pad_button_name: L2, GUIDE, VOL+...)
--chord L+R[,STEPS]              buttons down together
--drag 100,400,100,100[,STEPS]   a finger dragged (a flick when fast)
--touch-hold 320,240[,STEPS]     a long press
--fingers "100,100 300,300"[,STEPS]   fingers down together     --pinch 320,240,100,300[,STEPS]   two fingers apart
--stick 1,0[,STEPS]              the left stick held             --wait N   N steps of nothing
```

The script options run in order, each over as many steps as it says; `--frames N` is a minimum (the kit steps until
the script is done and nothing moves). The new ones go through the same paths as the hardware (the D-pad merge, the
repeat, the touch slop), as SDL events marked `injected` for `raw_event`. Sound runs in real time in tests too
(`SDL_AUDIODRIVER=dummy`).

## Build and package

Put the app in `apps/<id>/`: `app.ini`, `src/*.cpp`, and `icon.png` (or a `make_icon.py` that draws it). Then

```bash
python3 tools/build_apps.py host --app <id>     # build/apps/host/<id>/<exec>: run it on the Mac
python3 tools/build_apps.py device --app <id>   # zig c++ for aarch64 glibc 2.17, as the launcher
python3 tools/build_apps.py                     # every app, both
```

The device build is staged in `build/apps/device/<id>/`, checked with `python3 runtime/apps.py check`, and zipped
as `build/apps/<id>.zip` (one folder `<id>/` holding `app.ini`, the program and the icon). Copy the zip into
`/data/apps` on the handheld, or `python3 runtime/apps.py install build/apps/<id>.zip --root DIR`.

`app.ini` for a kit app:

```ini
schema=1
name=Calculator
exec=calculator
screens=both
rating=PEGI 3
category=tools
author=RG DS Core
version=1.0.0
icon=icon.png
```

Tests: `python3 -m unittest tests.test_appkit` (builds the host app, runs it headless, checks the arithmetic, the
state round trip, SIGTERM saving and the device zip; the device part is skipped without zig; then builds
`tests/probe.cpp` and checks every button, the scripts, fingers, keyboard, scroller, stage, linear flight, present
times, haptic labels, `tr()` and sound with SDL's dummy drivers).

## Not there yet

- The keyboard has no stamps/chat layer and no password mode; the kit has no pad name or "pad connected" call yet
  (Hardware test reads those itself, `apps/hwtest/src/sdl_extra.hpp`).
- Not run on the handheld: the sound device's open/close cycle on ALSA (amps off after the close, as the launcher
  measured), the triggers as L2/R2 through `SDL_GAMECONTROLLERCONFIG`, volume/power keys reaching SDL, touch pressure.
- A packaged SDK zip for other authors: today the kit builds from this repository's sources.
- Not run on the handheld: the two-window kmsdrm path, the touch mapping and the pad mapping (SDL's A/B/X/Y are what
  `SDL_GAMECONTROLLERCONFIG` names them) wait for the two-screen launch in `runtime/port_runner.py`. The top/bottom
  touch split (2026-12-01) is reasoned from SDL's evdev code (touch id = descriptor), not yet seen on the RG DS.
