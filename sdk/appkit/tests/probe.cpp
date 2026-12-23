// SPDX-License-Identifier: GPL-3.0-or-later
// A test app for rgds-appkit's newer pieces (tests/test_appkit.py builds and runs it headless): every button and
// the sticks, fingers and the raw event hook through the test scripts, the keyboard, the scroller, the stage, a
// linear flight, present times, haptic labels, tr(), and sound (a tone, a WAV, the idle close, recording).
// It prints what it saw on stdout, one "key: value" line each, when it ends.
#include "rgds/appkit.hpp"

#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <sstream>

namespace kit = rgds::appkit;
using kit::Button;
using kit::Canvas;
using kit::PadButton;
using kit::Screen;

class Probe : public kit::App {
public:
    bool keyboard_on = false, audio_test = false, record_test = false, fly_linear = false, save_early = false;
    std::string wav;
    std::vector<std::string> pad_log, button_log;
    std::map<std::string, int> held_steps;
    std::set<std::string> sticks;
    size_t max_fingers = 0, touches = 0, touch_downs = 0, touch_ups = 0;
    size_t top_max_fingers = 0, top_downs = 0, top_ups = 0, wrong_panel = 0;
    int taps = 0, top_taps = 0, top_moves = 0;
    int raw = 0, raw_injected = 0, done = 0, cancelled = 0, typed_events = 0, finished = 0, step = 0;
    double max_offset = 0, finished_ms = -1, closed_ms = -1, started_ms = 0, record_level = -200;
    bool ordered = true, was_open = false, rumbled = false;
    int max_scroll = 0, voice = 0;
    size_t recorded = 0;
    std::string record_note = "not tried", sound_note;
    kit::Keyboard keyboard;
    kit::Scroller list;

    void update(const kit::Input& in, double) override {
        step++;
        for (int i = 0; i < kit::pad_button_count; i++) {
            const std::string name = kit::pad_button_name(PadButton(i));
            if (in.pad_pressed(PadButton(i))) {
                pad_log.push_back("+" + name);
            }
            if (in.pad_released(PadButton(i))) {
                pad_log.push_back("-" + name);
            }
            if (in.pad_held(PadButton(i))) {
                held_steps[name]++;
            }
        }
        for (int i = 0; i < kit::button_count; i++) {
            if (in.pressed(Button(i))) {
                button_log.push_back(kit::button_name(Button(i)));
            }
        }
        char s[64];
        std::snprintf(s, sizeof s, "%.2f,%.2f", in.stick_x, in.stick_y);
        sticks.insert(s);
        max_fingers = std::max(max_fingers, in.fingers.size());
        touches += in.touches.size();
        uint32_t last = 0;
        for (const auto& t : in.touches) {
            if (t.ms < last) {
                ordered = false;
            }
            last = t.ms;
            touch_downs += t.phase == 0, touch_ups += t.phase == 2;
            wrong_panel += t.screen != Screen::Bottom;
        }
        // The top panel's touchscreen (2026-12-01): its own fields, never the bottom panel's.
        top_max_fingers = std::max(top_max_fingers, in.top_fingers.size());
        for (const auto& t : in.top_touches) {
            top_downs += t.phase == 0, top_ups += t.phase == 2;
            wrong_panel += t.screen != Screen::Top;
        }
        taps += in.touch.tap();
        top_taps += in.top_touch.tap();
        top_moves += in.top_touch.down && in.top_touch.moved;
        if (keyboard_on) {
            const int r = keyboard.update(in);
            done += r == kit::Keyboard::Done, cancelled += r == kit::Keyboard::Cancelled;
            typed_events += r == kit::Keyboard::Typed;
        } else {
            list.max = 2000;
            list.touch(in, now());
            if (list.step(now())) {
                animate();
            }
            max_offset = std::max(max_offset, list.offset());
            max_scroll = std::max(max_scroll, list.scroll);
        }
        if (fly_linear && step == 1) {
            kit::Flight f;
            f.from = {300, 400, 40, 40};
            f.to = {300, 40, 40, 40};
            f.arc = 0;
            f.linear = true;
            f.seconds = .5;
            f.draw = [this](Canvas& c, const kit::Box& at, double) {
                c.fill_rect(at.x, at.y, at.w, at.h, look().accent);
            };
            fly(f);
        }
        if (step == 2) {
            haptic(Haptic::Notify, 50), rumble(.5), rumbled = rumbling();
        }
        if (step == 3 && save_early) {
            save_soon();
        }
        if (step == 4) {
            rumble(0), rumbled = rumbled && !rumbling();
        }
        if (audio_test) {
            audio_step();
        }
        if (record_test) {
            record_step();
        }
        redraw();
    }

    void audio_step() {
        const double t = clock_ms();
        if (!voice && !started_ms) {
            started_ms = t;
            if (!wav.empty()) {
                const kit::Sound s = kit::load_wav(wav);
                sound_note = "channels " + std::to_string(s.channels) + " seconds " + std::to_string(s.seconds());
                voice = play_sound(s, .5);
            } else {
                voice = play_tone(440, .15);
            }
            if (!voice) {
                sound_note += " error " + audio_error();
                quit();
                return;
            }
        }
        if (audio_open()) {
            was_open = true;
        }
        if (finished_ms >= 0 && closed_ms < 0 && !audio_open()) {
            closed_ms = t - started_ms;
        }
        if (closed_ms >= 0 || t - started_ms > 8000) {
            quit();
        }
    }

    void sound_finished(int v) override {
        if (v == voice && finished_ms < 0) {
            finished_ms = clock_ms() - started_ms, finished++;
        }
    }

    void record_step() {
        const double t = clock_ms();
        if (!started_ms) {
            started_ms = t;
            record_note = start_recording() ? "on" : "error " + audio_error();
            if (!recording()) {
                quit();
                return;
            }
        }
        if (recording()) {
            record_level = std::max(record_level, recording_level());
        }
        recorded += take_recording().size();
        if (t - started_ms > 600) {
            stop_recording();
            record_note += recording() ? " still" : " stopped";
            quit();
        }
        wake_in(20);
    }

    // The services that need the kit, written where the test reads them.
    void save(kit::Store& s) const override {
        s.set("presents_top", long(presents(Screen::Top)));
        s.set("presents_bottom", long(presents(Screen::Bottom)));
        s.set("presented_top", presented_ms(Screen::Top));
        s.set("presented_bottom", presented_ms(Screen::Bottom));
        s.set("clock", clock_ms());
        s.set("language", language());
        s.set("tr_cancel", tr("Cancel"));
        s.set("tr_free", kit::tr("Done"));
        s.set("tr_unknown", tr("No such words here"));
        std::string labels;
        for (int i = 0; i < int(Haptic::Count); i++) {
            labels += std::string(i ? "|" : "") + haptic_label(Haptic(i));
        }
        s.set("haptics", labels);
        s.set("rumbled", rumbled);
    }

    void raw_event(const kit::RawEvent& r) override {
        raw++;
        raw_injected += r.injected;
    }

    void draw_top(Canvas& c) override { c.fill(look().background); }

    void draw_bottom(Canvas& c) override {
        play::backdrop(c, look());
        if (keyboard_on) {
            keyboard.draw_field(c, look(), font(), {20, 91, 600, 62}, tr("Search"));
            keyboard.draw(c, look(), font());
        }
    }

    // One bar across the hinge: stage y 400..600 (the top panel's 400-479, the lower one's 0-55).
    void draw_stage(Canvas& c, Screen, int top) override { c.fill_rect(100, 400 - top, 40, 200, kit::Rgb{255, 0, 0}); }
};

int main(int argc, char** argv) {
    Probe app;
    for (int i = 1; i < argc; i++) {
        if (!std::strcmp(argv[i], "--keyboard")) {
            app.keyboard_on = true;
        }
        if (!std::strcmp(argv[i], "--multiline")) {
            app.keyboard.multiline = true;
        }
        if (!std::strcmp(argv[i], "--audio")) {
            app.audio_test = true;
        }
        if (!std::strcmp(argv[i], "--record")) {
            app.record_test = true;
        }
        if (!std::strcmp(argv[i], "--save-early")) {
            app.save_early = true;
        }
        if (!std::strcmp(argv[i], "--fly-linear")) {
            app.fly_linear = true;
        }
        if (!std::strcmp(argv[i], "--wav") && i + 1 < argc) {
            app.wav = argv[i + 1];
        }
    }
    const int status = kit::run(app, {"Probe", "appkit-probe"}, argc, argv);
    auto join = [](const std::vector<std::string>& v) {
        std::string out;
        for (const auto& s : v) {
            out += (out.empty() ? "" : " ") + s;
        }
        return out;
    };
    std::printf("pad: %s\n", join(app.pad_log).c_str());
    std::printf("buttons: %s\n", join(app.button_log).c_str());
    for (const auto& [name, n] : app.held_steps) {
        std::printf("held %s: %d\n", name.c_str(), n);
    }
    std::printf("sticks: %s\n", join(std::vector<std::string>(app.sticks.begin(), app.sticks.end())).c_str());
    std::printf("max fingers: %zu\ntouches: %zu\ntouch downs: %zu\ntouch ups: %zu\nordered: %d\n", app.max_fingers,
                app.touches, app.touch_downs, app.touch_ups, int(app.ordered));
    std::printf("raw: %d\nraw injected: %d\n", app.raw, app.raw_injected);
    std::printf("top max fingers: %zu\ntop downs: %zu\ntop ups: %zu\nwrong panel: %zu\n", app.top_max_fingers,
                app.top_downs, app.top_ups, app.wrong_panel);
    std::printf("taps: %d\ntop taps: %d\ntop moves: %d\n", app.taps, app.top_taps, app.top_moves);
    std::string text;
    for (char c : app.keyboard.text) {
        text += c == '\n' ? std::string("\\n") : std::string(1, c);
    }
    std::printf("text: %s\ncursor: %d\ndone: %d\ncancelled: %d\ntyped: %d\n", text.c_str(), app.keyboard.cursor,
                app.done, app.cancelled, app.typed_events);
    std::printf("scroll: %d\nmax scroll: %d\nmax offset: %.1f\n", app.list.scroll, app.max_scroll, app.max_offset);
    std::printf("sound: %s\nwas open: %d\nfinished: %d after %.0f ms\nclosed after: %.0f ms\n", app.sound_note.c_str(),
                int(app.was_open), app.finished, app.finished_ms, app.closed_ms);
    std::printf("record: %s\nrecorded: %zu\nrecord level: %.1f\n", app.record_note.c_str(), app.recorded,
                app.record_level);
    return status;
}
