// SPDX-License-Identifier: GPL-3.0-or-later
// DS reading mode (docs/MANUALS_PLAN.md, phase 4): while DSCore shows both DS screens on the upper panel
// (rgds_set_reading), the bridge draws the game's scanned manual on the lower one with RG DS Play's reader
// (play/src/reader) and gives it the lower panel's touches. Two buttons at the top right: pause (hold the game while
// reading; kept in `settings`, off until chosen) and close.
//
// Touches arrive on the engine's event thread and the finished picture is asked for by its present threads, so the
// reader lives on a thread of its own, at normal priority: nothing is decoded or drawn on a thread the game needs.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace rgds {

struct ManualFiles {
    std::string rom, art; // the game and its library folder (play::find_manuals)
    std::string fonts;    // assets/fonts; the translations are beside it
    std::string preferences;
    std::string settings; // where "Pause while reading" is kept
};
// What a tap on one of the reader's buttons asks for.
enum class ManualRequest {
    None,
    Close,
    Pause
};

} // namespace rgds

#ifndef RGDS_MANUAL_READER
namespace rgds {
// Built without the reader (host tests of the rest of the bridge): no game has a manual.
class ManualReading {
public:
    bool open(const ManualFiles&) { return false; }

    void close() {}

    bool pause() const { return false; }

    void toggle_pause() {}

    ManualRequest touch(int, int, int) { return ManualRequest::None; }

    void fingers(const std::vector<std::pair<int, int>>&) {}

    void paint(uint32_t*, int, int, int) {}

    uint64_t serial() const { return 0; }
};
} // namespace rgds
#else
#include "reader/manual.hpp"
#include "ui/kit.hpp"
#include "ui/look.hpp"
#include "ui/words.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <memory>
#include <mutex>
#include <thread>
#ifdef __linux__
#include <sched.h>
#include <sys/resource.h>
#endif

namespace rgds {

class ManualReading {
public:
    // The buttons, in the 640x480 layout.
    static constexpr int button = 48, button_y = 12, close_x = 640 - 24 - button, pause_x = close_x - 12 - button;

    ~ManualReading() { close(); }

    // False when the game has no manual.
    bool open(const ManualFiles& files) {
        close();
        const auto manuals = play::find_manuals(files.rom, files.art);
        if (manuals.empty()) {
            return false;
        }
        files_ = files;
        {
            std::ifstream in(files_.settings);
            pause_ = false;
            for (std::string line; std::getline(in, line);) {
                if (line == "pause=1") {
                    pause_ = true;
                }
            }
        }
        pressed_ = ManualRequest::None;
        reading_touch_ = false;
        down_.clear();
        {
            std::lock_guard<std::mutex> hold(lock_);
            stop_ = false;
            input_.clear();
            notice_.clear();
            shown_pause_ = pause_;
        }
        const std::string place = files.art.empty() ? "" : files.art + "/manual-place.txt";
        thread_ = std::thread([this, path = manuals.front(), place] { work(path, place); });
        return true;
    }

    void close() {
        if (!thread_.joinable()) {
            return;
        }
        {
            std::lock_guard<std::mutex> hold(lock_);
            stop_ = true;
        }
        wake_.notify_all();
        thread_.join();
        std::lock_guard<std::mutex> hold(lock_);
        front_.clear();
        front_w_ = front_h_ = 0;
        ++serial_;
    }

    bool active() const { return thread_.joinable(); }

    bool pause() const { return pause_; }

    // The Pause button: turns "Pause while reading" over, keeps it and says what it now does.
    void toggle_pause() {
        pause_ = !pause_;
        if (!files_.settings.empty()) {
            const std::string pending = files_.settings + ".new";
            std::ofstream out(pending, std::ios::trunc);
            out << "pause=" << (pause_ ? 1 : 0) << '\n';
            out.close();
            if (!out || std::rename(pending.c_str(), files_.settings.c_str()) != 0) {
                std::fprintf(stderr, "RGDS: could not keep Pause while reading\n");
            }
        }
        {
            std::lock_guard<std::mutex> hold(lock_);
            shown_pause_ = pause_;
            notice_ = pause_ ? "Game paused while you read" : "Game keeps running while you read";
            notice_serial_++;
        }
        wake_.notify_all();
    }

    // A touch (0 down, 1 move, 2 up, 3 lost) in the 640x480 layout. A finger that came down on a button is that
    // button's: it asks for it when it lifts there. Every other finger is the reader's.
    ManualRequest touch(int kind, int x, int y) {
        if (kind == 0) {
            pressed_ = button_at(x, y);
            reading_touch_ = pressed_ == ManualRequest::None;
        }
        if (pressed_ != ManualRequest::None) {
            const ManualRequest asked = kind == 2 && button_at(x, y) == pressed_ ? pressed_ : ManualRequest::None;
            if (kind >= 2) {
                pressed_ = ManualRequest::None;
            }
            return asked;
        }
        if (!reading_touch_) {
            return ManualRequest::None; // a move or lift whose finger came down before this screen
        }
        if (kind >= 2) {
            reading_touch_ = false;
        }
        // A lost finger is not passed on: it was no tap and turns no page; the next touch starts afresh.
        if (kind != 3) {
            post({false, kind, x, y, {}});
        }
        return ManualRequest::None;
    }

    // Every finger on the panel (a pinch), in the same layout; asked after every poll, passed on when it changes.
    void fingers(const std::vector<std::pair<int, int>>& down) {
        if (pressed_ != ManualRequest::None || down == down_) {
            return;
        }
        const bool pinch = down.size() >= 2 || down_.size() >= 2;
        down_ = down;
        if (pinch) {
            post({true, 0, 0, 0, down});
        }
    }

    // The latest picture into a panel's frame (0xAARRGGBB rows, `pitch` words apart). The size asked for is the
    // size the next pictures are drawn at; black until the first one is ready. Any thread.
    void paint(uint32_t* px, int w, int h, int pitch) {
        std::lock_guard<std::mutex> hold(lock_);
        if (w != want_w_ || h != want_h_) {
            want_w_ = w;
            want_h_ = h;
            wake_.notify_all();
        }
        for (int y = 0; y < h; ++y) {
            uint32_t* row = px + size_t(y) * pitch;
            if (front_.empty()) {
                std::fill_n(row, w, 0xFF000000u);
                continue;
            }
            const uint32_t* from = front_.data() + size_t(y * front_h_ / h) * front_w_;
            if (front_w_ == w) {
                std::memcpy(row, from, size_t(w) * 4);
            } else {
                for (int x = 0; x < w; ++x) {
                    row[x] = from[x * front_w_ / w];
                }
            }
        }
    }

    // Changes with every new picture.
    uint64_t serial() const {
        std::lock_guard<std::mutex> hold(lock_);
        return serial_;
    }

private:
    struct Input {
        bool many = false;
        int kind = 0, x = 0, y = 0;
        std::vector<std::pair<int, int>> down;
    };

    static ManualRequest button_at(int x, int y) {
        if (y < 0 || y >= button_y + button + 6) {
            return ManualRequest::None;
        }
        if (x >= close_x - 6) {
            return ManualRequest::Close;
        }
        if (x >= pause_x - 6) {
            return ManualRequest::Pause;
        }
        return ManualRequest::None;
    }

    void post(Input input) {
        {
            std::lock_guard<std::mutex> hold(lock_);
            // A thread that has fallen behind needs the newest move, not every one.
            if (!input.many && input.kind == 1 && !input_.empty() && !input_.back().many && input_.back().kind == 1) {
                input_.back() = std::move(input);
            } else if (input_.size() < 256) {
                input_.push_back(std::move(input));
            }
        }
        wake_.notify_all();
    }

    // The engine's main thread may be real-time and pinned to a core of its own; this one and the reader's worker
    // (started from here, so it inherits) are neither.
    static void normal_priority() {
#ifdef __linux__
        sched_param none{};
        sched_setscheduler(0, SCHED_OTHER, &none);
        cpu_set_t all;
        CPU_ZERO(&all);
        for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
            CPU_SET(cpu, &all);
        }
        sched_setaffinity(0, sizeof all, &all);
        setpriority(PRIO_PROCESS, 0, 5);
#endif
    }

    void work(const std::string& path, const std::string& place) {
        normal_priority();
        play::Look look = play::load_look(files_.preferences);
        play::Font font;
        play::Words words;
        if (!files_.fonts.empty()) {
            font.load(files_.fonts, look.language);
            words.load(files_.fonts + "/../locales", look.language);
        }
        font.set_pixel(look.pixel_text);
        look.words = &words;
        auto reader = play::make_manual(path, place);
        std::fprintf(stderr, "RGDS: reading %s\n", path.c_str());

        using Clock = std::chrono::steady_clock;
        const auto began = Clock::now();
        uint64_t frame = 0, drawn_key = 0, drawn_notice = 0, notice_until = 0;
        bool drawn_pause = false, drawn_notice_on = false, first = true;
        play::Canvas canvas;
        std::vector<uint32_t> back;
        int w = 0, h = 0;
        std::unique_lock<std::mutex> hold(lock_);
        while (!stop_) {
            std::deque<Input> input;
            input.swap(input_);
            const int want_w = want_w_, want_h = want_h_;
            const bool pause = shown_pause_;
            const std::string notice = notice_;
            const uint64_t notice_serial = notice_serial_;
            hold.unlock();

            bool changed = first;
            for (const Input& in : input) {
                changed |= in.many ? reader->fingers(in.down) : reader->touch({play::Touch::Kind(in.kind), in.x, in.y});
            }
            // The reader counts time in frames of a sixtieth of a second.
            const uint64_t now = uint64_t(
                std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - began).count() * 60 / 1000000);
            if (now > frame || first) {
                // One step a frame, so a glide slows as it would in a game; after a long stall, one is enough.
                frame = now;
                reader->tick(frame);
            }
            if (notice_serial != drawn_notice) {
                drawn_notice = notice_serial;
                notice_until = frame + 150;
                changed = true;
            }
            const bool notice_on = !notice.empty() && frame < notice_until;
            if (want_w != w || want_h != h) {
                w = want_w;
                h = want_h;
                // The layout is 640x480; a larger panel (the RG DS Plus) is drawn at its own pixels.
                canvas.resize(640, 480, float(w) / 640);
                changed = true;
            }
            const uint64_t key = reader->key(frame);
            changed |= key != drawn_key || pause != drawn_pause || notice_on != drawn_notice_on;
            if (changed && w > 0 && h > 0) {
                drawn_key = key;
                drawn_pause = pause;
                drawn_notice_on = notice_on;
                first = false;
                font.set_scale(canvas.scale());
                reader->draw(canvas, look, font, frame);
                buttons(canvas, look, pause);
                if (notice_on && font.loaded()) {
                    const std::string& text = words(notice);
                    const int size = play::kit::body, width = std::min(592, font.measure(text, size) + 32);
                    play::raised(canvas, look, (640 - width) / 2, 480 - 72, width, 44, 14, look.panel);
                    font.draw(canvas, (640 - width) / 2 + 16, font.centred(size, 480 - 50),
                              font.fit(text, size, width - 32), size, look.ink);
                }
                // The canvas holds bytes R, G, B, X; a panel's frame is 0xAARRGGBB words.
                const int cw = canvas.pixel_w(), ch = canvas.pixel_h();
                back.resize(size_t(cw) * ch);
                const uint32_t* from = canvas.data();
                for (size_t i = 0; i < back.size(); ++i) {
                    const uint32_t v = from[i];
                    back[i] = 0xFF000000u | (v & 0xFF00u) | ((v & 0xFFu) << 16) | ((v >> 16) & 0xFFu);
                }
                hold.lock();
                front_.swap(back);
                front_w_ = cw;
                front_h_ = ch;
                ++serial_;
            } else {
                hold.lock();
            }
            if (!stop_ && input_.empty()) {
                wake_.wait_for(hold, std::chrono::milliseconds(16));
            }
        }
        hold.unlock();
        reader.reset();
    }

    static void buttons(play::Canvas& out, const play::Look& look, bool pause) {
        const auto face = [&](int x, bool lit) {
            play::raised(out, look, x, button_y, button, button, play::kit::radius, lit ? look.accent : look.panel);
            return lit ? look.on_accent : look.ink;
        };
        const play::Rgb bars = face(pause_x, pause);
        for (int bar : {-8, 3}) {
            out.rounded_rect(pause_x + button / 2 + bar, button_y + 14, 6, 20, 2, bars);
        }
        const play::Rgb cross = face(close_x, false);
        play::icon(out, look, play::Icon::Close, close_x + button / 2, button_y + button / 2, 24, cross);
    }

    ManualFiles files_;
    // The event thread's own.
    bool pause_ = false, reading_touch_ = false;
    ManualRequest pressed_ = ManualRequest::None;
    std::vector<std::pair<int, int>> down_;
    // Shared, under lock_.
    mutable std::mutex lock_;
    std::condition_variable wake_;
    std::thread thread_;
    bool stop_ = false, shown_pause_ = false;
    std::deque<Input> input_;
    std::string notice_;
    uint64_t notice_serial_ = 0, serial_ = 0;
    int want_w_ = 640, want_h_ = 480, front_w_ = 0, front_h_ = 0;
    std::vector<uint32_t> front_;
};

} // namespace rgds
#endif
