// SPDX-License-Identifier: GPL-3.0-or-later
// The companion of a DS game (docs/COMPANION.md#ds-games): while DSCore shows both DS screens on the upper panel
// (rgds_set_reading), the bridge draws it on the lower one and gives it that panel's touches, as it does a manual
// (manual_reading.hpp). It reads the game through two calls of the engine, never writes to it, and lives on a thread of
// its own at a low priority: nothing is looked up or drawn on a thread the game needs.
#pragma once
#include <cstdint>
#include <string>

namespace rgds {

struct CompanionFiles {
    std::string fonts, preferences;
    std::string settings; // where the layout and the corner button are kept
};

struct GameReads {
    // DSCore's rgds_read_memory and rgds_read_cartridge: bytes read, 0 when no game is there.
    int (*memory)(unsigned offset, unsigned char* to, unsigned size) = nullptr;
    int (*cartridge)(unsigned offset, unsigned char* to, unsigned size) = nullptr;
};

enum class CompanionRequest {
    None,
    Close,
    Layout
};

// The button in the touch screen's top right corner, in the 640x480 layout; the touch area is a little larger.
constexpr int companion_corner = 36, companion_corner_x = 640 - companion_corner - 6, companion_corner_y = 6;

inline bool on_companion_corner(int x, int y) {
    return x >= companion_corner_x - 8 && y < companion_corner_y + companion_corner + 8;
}

} // namespace rgds

#ifndef RGDS_MANUAL_READER
namespace rgds {
// Built without the player's drawing (host tests of the rest of the bridge): no game has a companion.
class DsCompanion {
public:
    static bool supports(const std::string&) { return false; }

    void load(const CompanionFiles&) {}

    bool open(const GameReads&) { return false; }

    void close() {}

    int mode() const { return 1; }

    void toggle_layout() {}

    bool corner() const { return false; }

    CompanionRequest touch(int, int, int) { return CompanionRequest::None; }

    void paint(uint32_t*, int, int, int) {}

    static void paint_corner(uint32_t*, int, int, int) {}

    uint64_t serial() const { return 0; }
};
} // namespace rgds
#else
#include "platform/pi_mutex.hpp"
#include "ds/pokemon_screen.hpp"
#include "ui/kit.hpp"
#include "ui/look.hpp"
#include "ui/words.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
#ifdef __linux__
#include <sched.h>
#include <sys/resource.h>
#endif

namespace rgds {

class DsCompanion {
public:
    ~DsCompanion() {
        close();
        finish();
    }

    // By the game code in the cartridge's header.
    static bool supports(const std::string& code) { return play::ds::PokemonBook::generation_of(code) != 0; }

    void load(const CompanionFiles& files) {
        files_ = files;
        std::ifstream in(files_.settings);
        for (std::string line; std::getline(in, line);) {
            if (line == "screens=large") {
                both_ = false;
            } else if (line == "corner=1") {
                corner_ = true;
            }
        }
        known_ = bool(std::ifstream(files_.settings));
    }

    bool open(const GameReads& reads) {
        close();
        finish();
        if (!reads.memory || !reads.cartridge) {
            return false;
        }
        reads_ = reads;
        if (!known_) {
            // Opened for the first time: from now on its corner button is there, until it is turned off in here.
            corner_ = true;
            keep();
        }
        {
            std::lock_guard<PiMutex> hold(lock_);
            stop_ = false;
            touches_.clear();
            asked_ = play::ds::PokemonScreen::Ask::None;
        }
        thread_ = std::thread([this] { work(); });
        return true;
    }

    // The thread ends on its own: it may be in the middle of a picture, and the game does not wait for that.
    void close() {
        std::lock_guard<PiMutex> hold(lock_);
        stop_ = true;
        front_.clear();
        front_w_ = front_h_ = 0;
        ++serial_;
        wake_.notify_all();
    }

    // The engine's layout (rgds_set_reading): both screens above, or the upper one alone.
    int mode() const { return both_ ? 1 : 3; }

    void toggle_layout() {
        both_ = !both_;
        keep();
        wake_.notify_all();
    }

    bool corner() const { return corner_; }

    // A touch (0 down, 1 move, 2 up, 3 lost) in the 640x480 layout. The buttons are the drawing thread's to know, so
    // what a tap asked for comes back with a later call: the bridge asks after every poll (kind -1: no touch).
    CompanionRequest touch(int kind, int x, int y) {
        std::unique_lock<PiMutex> hold(lock_);
        if (kind >= 0) {
            if (kind == 1 && !touches_.empty() && touches_.back().kind == 1) {
                touches_.back() = {kind, x, y};
            } else if (touches_.size() < 64) {
                touches_.push_back({kind, x, y});
            }
            wake_.notify_all();
        }
        const auto asked = asked_;
        asked_ = play::ds::PokemonScreen::Ask::None;
        hold.unlock();
        switch (asked) {
        case play::ds::PokemonScreen::Ask::Close:
            return CompanionRequest::Close;
        case play::ds::PokemonScreen::Ask::Layout:
            return CompanionRequest::Layout;
        case play::ds::PokemonScreen::Ask::Corner:
            corner_ = !corner_;
            keep();
            wake_.notify_all();
            break;
        case play::ds::PokemonScreen::Ask::None:
            break;
        }
        return CompanionRequest::None;
    }

    // The latest picture into a panel's frame (0xAARRGGBB rows, `pitch` words apart); the size asked for is the size
    // the next ones are drawn at. Any thread.
    void paint(uint32_t* px, int w, int h, int pitch) {
        std::lock_guard<PiMutex> hold(lock_);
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

    // The corner button over the game's own picture: a dark round with a small screen in it. Whole pixels only, so
    // drawing it over itself changes nothing.
    static void paint_corner(uint32_t* px, int w, int h, int pitch) {
        const float s = float(w) / 640;
        const auto at = [&](float v) {
            return int(v * s + 0.5f);
        };
        const auto box = [&](float x, float y, float bw, float bh, float r, uint32_t c) {
            const int x0 = at(x), y0 = at(y), x1 = std::min(w, at(x + bw)), y1 = std::min(h, at(y + bh));
            const float rr = r * s;
            for (int j = y0; j < y1; ++j) {
                for (int i = x0; i < x1; ++i) {
                    const float dx = std::max({float(x0) + rr - i - 0.5f, i + 0.5f - float(x1) + rr, 0.0f}),
                                dy = std::max({float(y0) + rr - j - 0.5f, j + 0.5f - float(y1) + rr, 0.0f});
                    if (dx * dx + dy * dy <= rr * rr) {
                        px[size_t(j) * pitch + i] = c;
                    }
                }
            }
        };
        const float x = companion_corner_x, y = companion_corner_y, n = companion_corner;
        box(x, y, n, n, 11, 0xFF5B7088u);
        box(x + 1.5f, y + 1.5f, n - 3, n - 3, 9.5f, 0xFF17202Eu);
        box(x + 8, y + 10, 20, 16, 3, 0xFFE9F4FFu);
        box(x + 10.5f, y + 12.5f, 15, 11, 1.5f, 0xFF17202Eu);
        box(x + 18.5f, y + 14, 5.5f, 5.5f, 2.75f, 0xFFE9F4FFu);
    }

    uint64_t serial() const {
        std::lock_guard<PiMutex> hold(lock_);
        return serial_;
    }

private:
    struct Touch {
        int kind = 0, x = 0, y = 0;
    };

    void finish() {
        if (thread_.joinable()) {
            thread_.join();
        }
    }

    void keep() {
        known_ = true;
        if (files_.settings.empty()) {
            return;
        }
        const std::string pending = files_.settings + ".new";
        std::ofstream out(pending, std::ios::trunc);
        out << "screens=" << (both_ ? "both" : "large") << "\ncorner=" << (corner_ ? 1 : 0) << '\n';
        out.close();
        if (!out || std::rename(pending.c_str(), files_.settings.c_str()) != 0) {
            std::fprintf(stderr, "RGDS: could not keep the companion's settings\n");
        }
    }

    // As the manual's reader: the engine's threads may be real-time and pinned; this one is neither.
    static void low_priority() {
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

    void work() {
        using Clock = std::chrono::steady_clock;
        low_priority();
        play::Look look = play::load_look(files_.preferences);
        play::Font font;
        play::Words words;
        if (!files_.fonts.empty()) {
            font.load(files_.fonts, look.language);
            words.load(files_.fonts + "/../locales", look.language);
        }
        font.set_pixel(look.pixel_text);
        look.words = &words;

        // The cartridge's names and pictures, read once a game (they are kept from one opening to the next).
        if (!screen_) {
            play::ds::Cartridge cartridge;
            play::ds::PokemonBook book;
            const auto read = [this](uint32_t offset, uint8_t* to, uint32_t size) {
                return reads_.cartridge(offset, to, size) == int(size);
            };
            const bool found = cartridge.open(read) && book.open(cartridge);
            std::fprintf(stderr, "RGDS: companion for %s%s\n", cartridge.code().c_str(),
                         found ? "" : ": the cartridge's files are not where they should be");
            screen_ = std::make_unique<play::ds::PokemonScreen>(std::move(book));
        }
        play::ds::Bytes ram;
        const auto began = Clock::now();
        auto look_at = began;
        uint64_t drawn = 0;
        bool shown_both = !both_, shown_corner = corner_;
        play::Canvas canvas;
        std::vector<uint32_t> back;
        int w = 0, h = 0;
        std::unique_lock<PiMutex> hold(lock_);
        while (!stop_) {
            std::vector<Touch> touches;
            touches.swap(touches_);
            const int want_w = want_w_, want_h = want_h_;
            hold.unlock();

            auto asked = play::ds::PokemonScreen::Ask::None;
            for (const Touch& t : touches) {
                if (const auto a = screen_->touch(t.kind, t.x, t.y); a != play::ds::PokemonScreen::Ask::None) {
                    asked = a;
                }
            }
            if (shown_both != both_ || shown_corner != corner_) {
                shown_both = both_;
                shown_corner = corner_;
                screen_->set_buttons(shown_both, shown_corner);
            }
            const auto now = Clock::now();
            if (now >= look_at) {
                // Twice a second: health and moves keep up with the battle, and it costs the game next to nothing.
                look_at = now + std::chrono::milliseconds(500);
                const int size = reads_.memory(0, nullptr, 0);
                if (size > 0) {
                    ram.resize(size_t(size));
                    if (reads_.memory(0, ram.data(), unsigned(size)) == size) {
                        screen_->update(ram);
                    }
                }
            }
            const uint64_t frame =
                uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(now - began).count() * 60 / 1000000);
            if (want_w != w || want_h != h) {
                w = want_w;
                h = want_h;
                canvas.resize(640, 480, float(w) / 640); // a larger panel (the RG DS Plus) at its own pixels
                drawn = 0;
            }
            const uint64_t key = screen_->key(look.animations ? frame : 0) + 1;
            const bool fresh = key != drawn && w > 0 && h > 0;
            if (fresh) {
                drawn = key;
                font.set_scale(canvas.scale());
                screen_->draw(canvas, look, font, look.animations ? frame : 0);
                // The canvas holds bytes R, G, B, X; a panel's frame is 0xAARRGGBB words.
                const int cw = canvas.pixel_w(), ch = canvas.pixel_h();
                back.resize(size_t(cw) * ch);
                const uint32_t* from = canvas.data();
                for (size_t i = 0; i < back.size(); ++i) {
                    const uint32_t v = from[i];
                    back[i] = 0xFF000000u | (v & 0xFF00u) | ((v & 0xFFu) << 16) | ((v >> 16) & 0xFFu);
                }
            }
            hold.lock();
            if (asked != play::ds::PokemonScreen::Ask::None) {
                asked_ = asked;
            }
            if (fresh && !stop_) {
                front_.swap(back);
                front_w_ = canvas.pixel_w();
                front_h_ = canvas.pixel_h();
                ++serial_;
            }
            if (!stop_ && touches_.empty()) {
                wake_.wait_for(hold, std::chrono::milliseconds(33));
            }
        }
    }

    CompanionFiles files_;
    GameReads reads_;
    std::atomic<bool> both_{true}, corner_{false};
    bool known_ = false;
    std::unique_ptr<play::ds::PokemonScreen> screen_; // the drawing thread's while there is one
    // Shared, under lock_.
    mutable PiMutex lock_;
    PiCondition wake_;
    std::thread thread_;
    bool stop_ = false;
    std::vector<Touch> touches_;
    play::ds::PokemonScreen::Ask asked_ = play::ds::PokemonScreen::Ask::None;
    uint64_t serial_ = 0;
    int want_w_ = 640, want_h_ = 480, front_w_ = 0, front_h_ = 0;
    std::vector<uint32_t> front_;
};

} // namespace rgds
#endif
