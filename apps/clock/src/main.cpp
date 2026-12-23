// SPDX-License-Identifier: GPL-3.0-or-later
// Clock for RG DS Core. The top panel shows (a big face, the world map with day and night, the timer's draining
// ring, the stopwatch with its laps, the next alarm); the bottom panel is the instrument you touch (your cities, the
// city list, the dial you turn with a finger to set timers and alarms, the stopwatch's buttons, the alarm list).
// Across the hinge: a lap flies up from the Lap button onto the list above, a started timer and a saved alarm fly up
// from the dial's readout to the big numbers.
//
// Alarms ring only while Clock is open: the handheld cannot yet be woken from sleep by its clock (the RTC wake is
// not reliable), and the app says so on the Alarms page. What nobody heard is reported, not rung late.
//
//   clock                       the app (rgds-appkit; --frames/--shot/--press/--tap as the kit documents)
//   clock --page N              start on page N (0 Clock, 1 World, 2 Timer, 3 Stopwatch, 4 Alarms)
//   clock --now SECONDS         pretend the wall clock started at this unix time (tests, screenshots)
//   clock --sleep-at STEP,S     tests: at that step the handheld slept S seconds (both clocks jump)
//   clock --set-clock-at STEP,S tests: at that step the wall clock is set S seconds on (or back, negative)
//   clock --sun SECONDS         no window: print the subsolar point at that unix time
//   clock --zones               no window: print how many zones the system has and where they come from
#include "draw.hpp"
#include "sound.hpp"
#include "world.hpp"
#include "world_map.hpp"

#include "rgds/appkit.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <functional>
#include <map>
#include <string>
#include <unistd.h>
#include <vector>

namespace kit = rgds::appkit;
using kit::Box;
using kit::Button;
using kit::Canvas;
using kit::Icon;
using kit::Rgb;
using kit::Screen;
using namespace clockapp;

namespace {

enum Page {
    ClockPage,
    WorldPage,
    TimerPage,
    StopwatchPage,
    AlarmsPage,
    page_count
};

const char* tab_names[page_count] = {"Clock", "World", "Timer", "Stopwatch", "Alarms"};

Box tab_track() {
    return {16, 10, 608, 44};
}

Box tab_box(int i) {
    const Box t = tab_track();
    const int x0 = t.x + t.w * i / page_count, x1 = t.x + t.w * (i + 1) / page_count;
    return {x0, t.y, x1 - x0, t.h};
}

const char* weekday_names[7] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
// Alarm days, bit 0 Monday to bit 6 Sunday.
const char* day_short[7] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
const char* month_names[12] = {"January", "February", "March",     "April",   "May",      "June",
                               "July",    "August",   "September", "October", "November", "December"};
const Rgb good{38, 166, 91}, bad{214, 58, 58}, sun_colour{255, 184, 48};
constexpr int max_cities = 8, max_alarms = 12, max_laps = 99, snooze_minutes = 9;
constexpr long ring_give_up_ms = 10 * 60 * 1000; // a ringing that nobody answers stops after ten minutes

std::string two(long v) {
    char b[24];
    std::snprintf(b, sizeof(b), "%02ld", v);
    return b;
}

int day_bit(int tm_wday) {
    return 1 << ((tm_wday + 6) % 7);
}

std::string clock_text(int h, int m, bool twelve) {
    if (twelve) {
        return std::to_string(h % 12 == 0 ? 12 : h % 12) + ":" + two(m);
    }
    return two(h) + ":" + two(m);
}

std::string am_pm(int h) {
    return kit::tr(h < 12 ? "AM" : "PM");
}

// A translated template with its {0}, {1}... (or {day}, {month}, {year}) filled in.
std::string fill(std::string s, const std::vector<std::pair<std::string, std::string>>& with) {
    for (const auto& [key, value] : with) {
        for (size_t at = s.find(key); at != std::string::npos; at = s.find(key, at + value.size())) {
            s.replace(at, key.size(), value);
        }
    }
    return s;
}

std::string fill(const std::string& s, const std::string& a, const std::string& b = "") {
    return fill(s, {{"{0}", a}, {"{1}", b}});
}

// The stopwatch: 03:21.4, 1:03:21.4
std::string stopwatch_text(long ms) {
    ms = std::max(0L, ms);
    const long tenths = ms / 100, s = tenths / 10, m = s / 60, h = m / 60;
    std::string t = two(m % 60) + ":" + two(s % 60) + "." + std::to_string(tenths % 10);
    return h ? std::to_string(h) + ":" + t : t;
}

// The timer, rounded up to whole seconds so it shows 00:01 until it is done: 05:00, 1:05:00
std::string timer_text(long ms) {
    const long s = (std::max(0L, ms) + 999) / 1000, m = s / 60, h = m / 60;
    std::string t = two(m % 60) + ":" + two(s % 60);
    return h ? std::to_string(h) + ":" + t : t;
}

// "in 9 h 12 min", "in 3 min", "in less than a minute", in the owner's language
std::string until_text(long seconds) {
    if (seconds < 60) {
        return kit::tr("in less than a minute");
    }
    const long m = (seconds + 59) / 60, h = m / 60, d = h / 24;
    if (d >= 2) {
        return fill(kit::tr("in {0} days"), std::to_string(d));
    }
    if (h) {
        return fill(kit::tr("in {0} h {1} min"), std::to_string(h), std::to_string(m % 60));
    }
    return fill(kit::tr("in {0} min"), std::to_string(m));
}

// "8 h ahead", "5:30 h behind", "Same time as here" (world.hpp's relation_text), translated
std::string relation_words(long seconds) {
    if (seconds == 0) {
        return kit::tr("Same time as here");
    }
    const long a = std::labs(seconds);
    const std::string span = std::to_string(a / 3600) + (a % 3600 ? ":" + two((a % 3600) / 60) : "");
    return fill(kit::tr(seconds < 0 ? "{0} h behind" : "{0} h ahead"), span);
}

struct Alarm {
    int hour = 7, minute = 0;
    int days = 0; // bit 0 Monday .. bit 6 Sunday; 0 rings once
    bool on = true;
    long snooze = 0; // unix seconds when a snoozed ring comes back, 0 none
    long rung = 0;   // the local date it last rang (YYYYMMDD): once a day, also when autumn repeats an hour
};

std::string alarm_item(const Alarm& a) {
    char b[80];
    if (a.rung) {
        std::snprintf(b, sizeof(b), "%d:%d:%d:%d:%ld:%ld", a.hour, a.minute, a.days, a.on ? 1 : 0, a.snooze, a.rung);
    } else {
        std::snprintf(b, sizeof(b), "%d:%d:%d:%d:%ld", a.hour, a.minute, a.days, a.on ? 1 : 0, a.snooze);
    }
    return b;
}

Alarm alarm_from(const std::string& s) {
    Alarm a;
    int on = 1;
    long snooze = 0, rung = 0;
    if (std::sscanf(s.c_str(), "%d:%d:%d:%d:%ld:%ld", &a.hour, &a.minute, &a.days, &on, &snooze, &rung) >= 2) {
        a.hour = std::clamp(a.hour, 0, 23);
        a.minute = std::clamp(a.minute, 0, 59);
        a.days &= 0x7f;
        a.on = on != 0;
        a.snooze = snooze;
        a.rung = rung;
    }
    return a;
}

long ymd(const std::tm& tm) {
    return (tm.tm_year + 1900) * 10000L + (tm.tm_mon + 1) * 100L + tm.tm_mday;
}

// A steady clock that keeps counting through suspend (CLOCK_BOOTTIME on Linux), for running timers and stopwatches:
// setting the wall clock (by hand, or the network's time) does not move them.
long steady_ms() {
    timespec ts{};
#ifdef CLOCK_BOOTTIME
    clock_gettime(CLOCK_BOOTTIME, &ts);
#else
    clock_gettime(CLOCK_MONOTONIC, &ts);
#endif
    return long(ts.tv_sec) * 1000 + long(ts.tv_nsec / 1000000);
}

// key=value lines of the launcher's system.ini ($RGDS_DATA): the timezone and the date order the owner chose.
std::map<std::string, std::string> system_ini() {
    std::map<std::string, std::string> out;
    const char* data = std::getenv("RGDS_DATA");
    if (!data || !*data) {
        return out;
    }
    FILE* f = std::fopen((std::string(data) + "/system.ini").c_str(), "r");
    if (!f) {
        return out;
    }
    char line[512];
    while (std::fgets(line, sizeof(line), f)) {
        std::string s = line;
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) {
            s.pop_back();
        }
        const auto eq = s.find('=');
        if (eq != std::string::npos && s[0] != '#') {
            out[s.substr(0, eq)] = s.substr(eq + 1);
        }
    }
    std::fclose(f);
    return out;
}

// System > Date format: 0 DD/MM, 1 MM/DD, 2 DD.MM, 3 YYYY-MM-DD, 4 DD-MM-YYYY (src/launcher/settings.hpp).
int date_format() {
    const auto ini = system_ini();
    const auto it = ini.find("date_format");
    return it == ini.end() ? 0 : std::clamp(std::atoi(it->second.c_str()), 0, 4);
}

std::string days_text(int days) {
    if (days == 0) {
        return kit::tr("Once");
    }
    if (days == 0x7f) {
        return kit::tr("Every day");
    }
    if (days == 0x1f) {
        return kit::tr("Weekdays");
    }
    if (days == 0x60) {
        return kit::tr("Weekends");
    }
    std::string s;
    for (int i = 0; i < 7; i++) {
        if (days & (1 << i)) {
            s += (s.empty() ? "" : ", ") + kit::tr(day_short[i]);
        }
    }
    return s;
}

// A dial turned by a finger around its centre, one detent at a time.
struct Dial {
    double cx = 206, cy = 264, r = 182;
    int per_turn = 60;
    bool dragging = false, edge_told = false;
    double last = 0, rest = 0;    // the finger's angle and what it turned past the last detent (turns)
    double shown = 0, target = 0; // the knob (turns, unwrapped)
    int lx = -1, ly = -1;

    double distance(int x, int y) const { return std::hypot(x - cx, y - cy); }

    bool hit(int x, int y) const { return distance(x, y) <= r + 16; }

    bool on_scale(int x, int y) const { return distance(x, y) >= r - 40 && distance(x, y) <= r + 16; }

    double angle(int x, int y) const {
        double a = std::atan2(x - cx, -(y - cy)) / (2 * pi);
        return a < 0 ? a + 1 : a;
    }

    // Point the knob at `value` the short way round from where it is.
    void aim(int value) {
        const double want = double(((value % per_turn) + per_turn) % per_turn) / per_turn;
        target = want + std::round(target - want);
    }
};

class ClockApp : public kit::App {
public:
    int start_page = -1;
    bool virtual_clock = false; // --frames or --now: the wall clock runs on the kit's steps
    double start_wall = 0;      // --now
    // Tests: at step N the handheld sleeps for S seconds (both clocks jump), or someone sets the wall clock by S.
    long sleep_step = -1, sleep_s = 0, set_step = -1, set_s = 0;

    ClockApp() : zones_(load_zones()) {
        for (size_t i = 0; i < zones_.size(); i++) {
            zone_index_[zones_[i].name] = int(i);
        }
        here_ = own_zone_name();
        alarm_dial_.cx = 186, alarm_dial_.cy = 240, alarm_dial_.r = 156, alarm_dial_.per_turn = 24;
    }

    // ---- state -------------------------------------------------------------------------------------------------
    void load(const kit::Store& s) override {
        page_ = int(std::clamp(s.integer("page", 0), 0L, long(page_count - 1)));
        if (s.has("cities.count")) {
            pinned_ = s.list("cities");
        } else {
            pinned_ = {"America/New_York", "Europe/London", "Asia/Tokyo"};
        }
        pinned_.erase(
            std::remove_if(pinned_.begin(), pinned_.end(), [&](const std::string& z) { return !zone_index_.count(z); }),
            pinned_.end());
        if (pinned_.size() > size_t(max_cities)) {
            pinned_.resize(max_cities);
        }
        region_ = int(std::clamp(s.integer("world.region", 0), 0L, long(region_count - 1)));
        alarms_.clear();
        for (const auto& item : s.list("alarms")) {
            if (alarms_.size() < size_t(max_alarms)) {
                alarms_.push_back(alarm_from(item));
            }
        }
        alarm_minute_ = s.integer("alarm.minute", 0);
        timer_min_ = int(std::clamp(s.integer("timer.min", 5), 0L, 99L));
        timer_sec_ = int(std::clamp(s.integer("timer.sec", 0), 0L, 59L));
        timer_state_ = TimerState(std::clamp(s.integer("timer.state", 0), 0L, 3L));
        timer_end_wall_ = s.integer("timer.end", 0);
        timer_left_ = s.integer("timer.left", 0);
        timer_total_ = s.integer("timer.total", 0);
        if (timer_state_ == TimerDone) {
            timer_state_ = TimerIdle;
        }
        sw_running_ = s.integer("sw.running", 0) != 0;
        sw_start_wall_ = s.integer("sw.start", 0);
        sw_acc_ = s.integer("sw.acc", 0);
        laps_.clear();
        for (const auto& v : s.list("laps")) {
            laps_.push_back(std::atol(v.c_str()));
        }
        missed_ = s.get("missed");
        night_ = s.integer("night", 0) != 0;
        tab_ = page_;
    }

    void save(kit::Store& s) const override {
        s.set("page", page_);
        s.set_list("cities", pinned_);
        s.set("world.region", region_);
        std::vector<std::string> items;
        for (const auto& a : alarms_) {
            items.push_back(alarm_item(a));
        }
        s.set_list("alarms", items);
        s.set("alarm.minute", alarm_minute_);
        s.set("timer.min", timer_min_);
        s.set("timer.sec", timer_sec_);
        s.set("timer.state", int(timer_state_ == TimerDone ? TimerIdle : timer_state_));
        // Running spans live on the steady clock; on disk they are wall times, to re-base after a restart.
        const long wall = wall_ms(), steady = mono_ms();
        s.set("timer.end", started_ && timer_state_ == TimerRunning ? wall + (timer_end_ - steady) : timer_end_wall_);
        s.set("timer.left", timer_left_);
        s.set("timer.total", timer_total_);
        s.set("sw.running", sw_running_);
        s.set("sw.start", started_ && sw_running_ ? wall - (steady - sw_start_) : sw_start_wall_);
        s.set("sw.acc", sw_acc_);
        std::vector<std::string> laps;
        for (long v : laps_) {
            laps.push_back(std::to_string(v));
        }
        s.set_list("laps", laps);
        s.set("missed", missed_);
        s.set("night", night_);
    }

    // ---- the step ----------------------------------------------------------------------------------------------
    void update(const kit::Input& in, double dt) override {
        if (!started_) {
            first_step();
        }
        if (virtual_clock) {
            steps_++;
            if (steps_ == sleep_step) {
                skip_ms_ += sleep_s * 1000, wall_skip_ms_ += sleep_s * 1000;
            }
            if (steps_ == set_step) {
                wall_skip_ms_ += set_s * 1000;
            }
        }
        const long ms = wall_ms();
        tick(ms);
        if (ringing_ != RingNone) {
            ring_input(in);
        } else if (night_) {
            night_input(in);
        } else {
            if (!editing()) {
                if (in.pressed(Button::L)) {
                    go(page_ - 1);
                }
                if (in.pressed(Button::R)) {
                    go(page_ + 1);
                }
                if (in.touch.tap() && tab_track().contains(in.touch.x, in.touch.y) &&
                    tab_track().contains(in.touch.start_x, in.touch.start_y)) {
                    for (int i = 0; i < page_count; i++) {
                        if (tab_box(i).contains(in.touch.x, in.touch.y)) {
                            go(i);
                        }
                    }
                }
            }
            switch (page_) {
            case ClockPage:
                clock_input(in);
                break;
            case WorldPage:
                world_input(in, dt);
                break;
            case TimerPage:
                timer_input(in);
                break;
            case StopwatchPage:
                stopwatch_input(in);
                break;
            case AlarmsPage:
                alarms_input(in);
                break;
            default:
                break;
            }
        }
        motion(dt);
        schedule();
    }

    void draw_top(Canvas& c) override;
    void draw_bottom(Canvas& c) override;

    // For --sun / tests.
    static void print_sun(double t) {
        const Sun s = sun_at(t);
        std::printf("subsolar lat %.3f lon %.3f eot %.2f min\n", s.lat, s.lon, s.eot_minutes);
    }

private:
    enum TimerState {
        TimerIdle,
        TimerRunning,
        TimerPaused,
        TimerDone
    };

    enum Ring {
        RingNone,
        RingAlarm,
        RingTimer
    };

    std::vector<Zone> zones_;
    std::map<std::string, int> zone_index_;
    std::string here_; // the system's own zone name, "" when unknown
    mutable Clocks clocks_;
    kit::Sound alarm_sound_, timer_sound_;
    int voice_ = 0;
    long rumble_until_ = 0;

    bool started_ = false;
    uint32_t kit0_ = 0;
    double wall0_ = 0;

    int page_ = 0;
    double tab_ = 0;
    long last_second_ = -1, last_minute_ = -1, last_tenth_ = -1, last_timer_second_ = -1;

    // World.
    std::vector<std::string> pinned_;
    int region_ = 0;
    double region_shown_ = 0;
    std::vector<int> rows_; // zone indexes of the region's list
    int focus_ = -1;        // a row of rows_
    double scroll_ = 0, scroll_target_ = 0, fling_ = 0;
    double drag_from_ = 0;
    bool dragging_list_ = false;
    int drag_last_y_ = 0;
    uint32_t drag_last_ms_ = 0;
    mutable Canvas list_canvas_, laps_canvas_;
    mutable Canvas map_base_, map_lit_;
    mutable long map_minute_ = -1;
    mutable bool map_dark_ = false;
    mutable Rgb map_accent_{};
    mutable float map_scale_ = 0;

    // Timer: timer_end_ on the steady clock while running (timer_end_wall_ as read from disk, until the first step).
    TimerState timer_state_ = TimerIdle;
    int timer_min_ = 5, timer_sec_ = 0, timer_field_ = 0; // 0 minutes, 1 seconds
    long timer_end_ = 0, timer_end_wall_ = 0, timer_left_ = 0, timer_total_ = 0;
    Dial timer_dial_;
    bool timer_flying_ = false;
    double timer_press_[2] = {};

    // Stopwatch: sw_start_ on the steady clock while running.
    bool sw_running_ = false;
    long sw_start_ = 0, sw_start_wall_ = 0, sw_acc_ = 0;
    std::vector<long> laps_; // the running total at each lap
    int hidden_laps_ = 0;
    int laps_scroll_ = 0; // rows scrolled down from the newest (Up/Down on the Stopwatch page)
    double lap_arrive_ = 0;
    double sw_press_[3] = {};

    // Alarms.
    std::vector<Alarm> alarms_;
    long alarm_minute_ = 0; // the last minute checked for alarms (unix minutes)
    int alarm_focus_ = 0;
    kit::Scroller alarm_list_;
    bool alarm_touching_ = false; // a finger that came down on the list
    int edit_ = -2;               // -2 not editing, -1 a new alarm, else the alarm's index
    Alarm draft_;
    int edit_field_ = 0; // 0 hour, 1 minute
    int edit_day_ = -1;  // the day chip the pad is on, -1 when it is on the hour or minute
    Dial alarm_dial_;
    bool alarm_flying_ = false;
    bool show_focus_ = false;
    std::vector<int> ring_queue_; // alarms due while something else rang
    std::string missed_;          // "07:00": an alarm nobody heard (asleep, closed, unanswered), until seen
    std::string ended_;           // "Timer ended at 14:37", the same for the timer

    // The last thing deleted or reset, for a few seconds: the same key or button brings it back.
    enum UndoKind {
        UndoNone,
        UndoTimer,
        UndoLaps,
        UndoAlarm
    } undo_ = UndoNone;

    long undo_until_ = 0; // on the steady clock
    Alarm undo_alarm_;
    TimerState undo_timer_state_ = TimerIdle;
    long undo_timer_end_ = 0, undo_timer_left_ = 0, undo_timer_total_ = 0;
    long undo_acc_ = 0;
    std::vector<long> undo_laps_;

    // Ringing.
    Ring ringing_ = RingNone;
    int ring_alarm_ = -1;
    long ring_since_ = 0, next_chime_ = 0; // on the steady clock: setting the time does not silence a ring
    double pulse_ = 0;

    // The wall clock against the steady one: a jump means someone set the time.
    long clock_gap_ = 0;
    long mono0_ = 0;
    long steps_ = 0, skip_ms_ = 0, wall_skip_ms_ = 0; // the test clocks' jumps

    // Nightstand: a dim face to sleep beside; a tap lights it for a while.
    bool night_ = false;
    long night_lit_until_ = 0;

    bool editing() const { return edit_ != -2; }

    // ---- time --------------------------------------------------------------------------------------------------
    void first_step() {
        started_ = true;
        kit0_ = now();
        mono0_ = steady_ms();
        if (virtual_clock) {
            wall0_ = start_wall > 0 ? start_wall * 1000
                                    : double(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                 std::chrono::system_clock::now().time_since_epoch())
                                                 .count());
        }
        if (start_page >= 0) {
            page_ = std::clamp(start_page, 0, page_count - 1), tab_ = page_;
        }
        region_shown_ = region_;
        rebuild_rows();
        const long wall = wall_ms(), steady = mono_ms();
        clock_gap_ = wall - steady;
        const long minute = wall / 60000;
        // Alarms are not rung for minutes that passed while the app was closed, they are reported; a minute from a
        // clock that was ahead (then put right) must not hold them back either.
        if (alarm_minute_ > 0 && alarm_minute_ < minute - 1) {
            missed_while_closed(alarm_minute_, minute);
        }
        alarm_minute_ = minute - 1;
        if (night_) {
            night_lit_until_ = steady + night_lit_ms; // lit at first, so it is plain what is open
        }
        // Running spans move onto the steady clock.
        if (timer_state_ == TimerRunning) {
            if (timer_end_wall_ <= wall - timer_grace_ms) {
                // It ended long ago, while the app was closed: say when, rather than ring now.
                timer_ended(timer_end_wall_);
            } else {
                timer_end_ = steady + (timer_end_wall_ - wall);
            }
        }
        if (sw_running_) {
            sw_start_ = steady - (wall - sw_start_wall_);
        }
        timer_dial_.aim(timer_field_ ? timer_sec_ : timer_min_);
        timer_dial_.shown = timer_dial_.target;
        alarm_list_.max = alarm_scroll_max();
    }

    static constexpr long timer_grace_ms = 60 * 1000;

    std::string time_words(int hour, int minute) const {
        return clock_text(hour, minute, look().twelve_hour) + (look().twelve_hour ? " " + am_pm(hour) : std::string());
    }

    // A timer nobody was there for (the app closed, the handheld asleep, ten minutes of ringing): when it ended, said
    // now and kept on the Timer page.
    void timer_ended(long end_wall_ms) {
        const Local end = here_time(std::time_t(end_wall_ms / 1000));
        const std::string at = time_words(end.tm.tm_hour, end.tm.tm_min);
        timer_state_ = TimerIdle;
        ended_ = fill(tr("Timer ended at {0}"), at);
        toast(ended_, 0);
        std::printf("timer ended: %s\n", at.c_str());
        std::fflush(stdout);
        save_soon();
        redraw();
    }

    // An alarm nobody heard: said now, and kept on the Clock and Alarms pages and the Nightstand until seen.
    void miss(const Alarm& a) {
        missed_ = time_words(a.hour, a.minute);
        toast(fill(tr("Missed alarm {0}"), missed_), 2);
        std::printf("missed: %s\n", missed_.c_str());
        std::fflush(stdout);
        haptic(Haptic::Notify);
        save_soon();
        redraw();
    }

    // The alarms whose time came between unix minute `last` (checked before the app closed) and `minute`: a one-time
    // alarm is over, not due again tomorrow; the newest is reported.
    void missed_while_closed(long last, long minute) {
        long newest = 0;
        int which = -1;
        for (size_t i = 0; i < alarms_.size(); i++) {
            Alarm& a = alarms_[i];
            Alarm plain = a;
            plain.snooze = 0; // a snooze is check_alarms' to ring or report
            const long when = next_ring(plain, std::time_t(last * 60));
            if (!when || when >= minute * 60) {
                continue;
            }
            if (!a.days) {
                a.on = false;
                a.rung = ymd(here_time(std::time_t(when)).tm);
                save_soon();
            }
            if (when > newest) {
                newest = when, which = int(i);
            }
        }
        if (which >= 0) {
            miss(alarms_[size_t(which)]);
        }
    }

    long wall_ms() const {
        if (virtual_clock) {
            return long(wall0_) + long(now() - kit0_) + wall_skip_ms_;
        }
        return long(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
                .count());
    }

    // The steady clock (counts through suspend; tests run it on the kit's steps like the wall clock).
    long mono_ms() const {
        if (virtual_clock) {
            return mono0_ + long(now() - kit0_) + skip_ms_;
        }
        return steady_ms();
    }

    std::time_t wall_s() const { return std::time_t(wall_ms() / 1000); }

    Local here_time(std::time_t t) { return clocks_.local(t); }

    // The owner's zone: TZ when it names one, else the launcher's System > Timezone (TZ is then a fixed rule such as
    // "<+0200>-2" when Daylight saving is forced), else /etc/localtime.
    std::string own_zone_name() const {
        std::string tz;
        if (const char* v = std::getenv("TZ"); v && *v) {
            tz = v[0] == ':' ? v + 1 : v;
        }
        if (!tz.empty() && zone_index_.count(tz)) {
            return tz;
        }
        const auto ini = system_ini();
        if (const auto it = ini.find("timezone"); it != ini.end() && zone_index_.count(it->second)) {
            return it->second;
        }
        char link[512];
        const ssize_t n = readlink("/etc/localtime", link, sizeof(link) - 1);
        if (n > 0) {
            link[n] = 0;
            const char* at = std::strstr(link, "zoneinfo/");
            if (at && zone_index_.count(at + 9)) {
                return at + 9;
            }
        }
        return tz;
    }

    // Wake on the next thing that changes on screen or needs doing: the second hand, the timer's seconds, the
    // stopwatch's tenths, the next minute (city times, alarms) and the timer's end.
    void schedule() {
        const long ms = wall_ms(), steady = mono_ms();
        long wait = 60000 - ms % 60000;
        if (page_ == ClockPage && !editing() && !night_) {
            wait = std::min(wait, 1000 - ms % 1000);
        }
        if (timer_state_ == TimerRunning) {
            const long left = timer_end_ - steady;
            if (left <= 0) {
                wait = 0;
            } else if (page_ == TimerPage && !night_) {
                wait = std::min(wait, left % 1000 ? left % 1000 : 1000L);
            } else {
                wait = std::min(wait, left);
            }
        }
        if (sw_running_ && page_ == StopwatchPage && !night_) {
            wait = std::min(wait, 100 - (steady - sw_start_) % 100);
        }
        if (ringing_ != RingNone) {
            wait = std::min(wait, 33L);
        }
        if (night_ && night_lit_until_) {
            wait = std::min(wait, std::max(0L, night_lit_until_ - steady));
        }
        if (undo_) {
            wait = std::min(wait, std::max(0L, undo_until_ - steady));
        }
        for (const auto& a : alarms_) {
            if (a.snooze) {
                wait = std::min(wait, std::max(0L, a.snooze * 1000 - ms));
            }
        }
        wake_in(int(std::max(1L, wait + 1)));
    }

    // What changed with the clock since the last step.
    void tick(long ms) {
        const long steady = mono_ms();
        const long second = ms / 1000, minute = ms / 60000;
        // Someone set the clock (by hand or the network's time): the alarms start over from this minute rather than
        // ringing for every minute jumped over, or waiting for minutes that already passed.
        const long gap = ms - steady;
        if (std::labs(gap - clock_gap_) > 90 * 1000) {
            alarm_minute_ = minute - 1;
        }
        clock_gap_ = gap;
        if (second != last_second_) {
            last_second_ = second;
            if (page_ == ClockPage && !night_) {
                redraw(Screen::Top);
            }
        }
        if (minute != last_minute_) {
            last_minute_ = minute;
            redraw();
        }
        if (undo_ && steady >= undo_until_) {
            undo_ = UndoNone, redraw();
        }
        if (night_lit_until_ && steady >= night_lit_until_) {
            night_lit_until_ = 0, redraw();
        }
        if (sw_running_ && page_ == StopwatchPage) {
            const long tenth = (steady - sw_start_) / 100;
            if (tenth != last_tenth_) {
                last_tenth_ = tenth, redraw(Screen::Top);
            }
        }
        if (timer_state_ == TimerRunning) {
            const long left = timer_end_ - steady;
            const long s = (std::max(0L, left) + 999) / 1000;
            if (s != last_timer_second_) {
                last_timer_second_ = s;
                if (page_ == TimerPage) {
                    redraw(Screen::Top);
                }
            }
            if (left < -timer_grace_ms) {
                timer_ended(ms + left); // the handheld slept past it: too late to ring
            } else if (left <= 0) {
                timer_state_ = TimerDone;
                save_soon();
                if (ringing_ == RingNone) {
                    start_ring(RingTimer, -1);
                } else {
                    ring_queue_.push_back(-1);
                }
            }
        }
        check_alarms(ms);
        if (ringing_ != RingNone) {
            const long rang = steady - ring_since_;
            if (rang > ring_give_up_ms) {
                give_up();
            } else if (steady >= next_chime_) {
                if (alarm_sound_.samples.empty()) {
                    alarm_sound_ = chime::alarm(), timer_sound_ = chime::timer();
                }
                if (voice_) {
                    stop_sound(voice_);
                }
                const bool alarm = ringing_ == RingAlarm;
                // An alarm starts soft and climbs to full over a minute; the motor joins after half a minute. The
                // timer is short and wanted: full at once.
                const double volume = alarm ? .3 + .6 * std::min(1.0, double(rang) / rise_ms) : .9;
                voice_ = play_sound(alarm ? alarm_sound_ : timer_sound_, volume);
                if (!alarm || rang >= rise_ms / 2) {
                    // The motor with each chime (the owner's Game rumble strength; nothing when that is off).
                    rumble(.8);
                    rumble_until_ = steady + 650;
                }
                next_chime_ = steady + (alarm ? 2400 : 1600);
            }
        }
        if (rumble_until_ && steady >= rumble_until_) {
            rumble(0), rumble_until_ = 0;
        }
    }

    static constexpr long rise_ms = 60 * 1000;

    // Whether alarm `a` is due in the minute that starts at unix minute `m`: its time on one of its days, or, on the
    // night the clocks go forward past its time, the first minute after the gap. Once a local date.
    bool due(const Alarm& a, long m) {
        if (!a.on) {
            return false;
        }
        const Local l = here_time(std::time_t(m * 60));
        if (a.rung == ymd(l.tm)) {
            return false;
        }
        if (a.days && !(a.days & day_bit(l.tm.tm_wday))) {
            return false;
        }
        if (a.hour == l.tm.tm_hour && a.minute == l.tm.tm_min) {
            return true;
        }
        const Local before = here_time(std::time_t((m - 1) * 60));
        if (before.offset >= l.offset || before.tm.tm_yday != l.tm.tm_yday) {
            return false;
        }
        const int want = a.hour * 60 + a.minute;
        const int from = before.tm.tm_hour * 60 + before.tm.tm_min + 1, to = l.tm.tm_hour * 60 + l.tm.tm_min;
        return want >= from && want < to; // its time does not exist today: ring as the gap ends
    }

    void check_alarms(long ms) {
        const long minute = ms / 60000;
        if (ringing_ == RingNone) {
            for (size_t i = 0; i < alarms_.size(); i++) {
                if (alarms_[i].snooze && ms >= alarms_[i].snooze * 1000) {
                    const bool late = ms / 60000 - alarms_[i].snooze / 60 > catch_up_minutes;
                    alarms_[i].snooze = 0;
                    save_soon();
                    if (late) {
                        miss(alarms_[i]);
                        continue;
                    }
                    start_ring(RingAlarm, int(i));
                    return;
                }
            }
        }
        if (minute < alarm_minute_) {
            alarm_minute_ = minute - 1; // the clock went back
        }
        if (minute <= alarm_minute_) {
            return;
        }
        // Every minute since the last check (a long step, or a sleep the handheld woke from): the last quarter of an
        // hour still rings, anything older is reported as missed.
        const long first = std::max(alarm_minute_ + 1, minute - 24 * 60);
        alarm_minute_ = minute;
        // The minute is kept so the next start knows what it missed: with every save, and now and then in case the
        // power goes, not each minute (it wrote the card all night).
        if (minute % 15 == 0 && std::any_of(alarms_.begin(), alarms_.end(), [](const Alarm& a) { return a.on; })) {
            save_soon();
        }
        for (long m = first; m <= minute; m++) {
            for (size_t i = 0; i < alarms_.size(); i++) {
                Alarm& a = alarms_[i];
                if (!due(a, m)) {
                    continue;
                }
                a.rung = ymd(here_time(std::time_t(m * 60)).tm);
                save_soon();
                if (!a.days) {
                    a.on = false; // rings once
                }
                if (m < minute - catch_up_minutes) {
                    miss(a);
                    continue;
                }
                if (ringing_ == RingNone) {
                    start_ring(RingAlarm, int(i));
                } else if (ring_alarm_ != int(i) &&
                           std::find(ring_queue_.begin(), ring_queue_.end(), int(i)) == ring_queue_.end()) {
                    ring_queue_.push_back(int(i));
                }
            }
        }
    }

    static constexpr long catch_up_minutes = 15;

    // When the alarm rings next (unix seconds), 0 when it is off.
    long next_ring(const Alarm& a, std::time_t now_s) {
        if (a.snooze) {
            return a.snooze;
        }
        if (!a.on) {
            return 0;
        }
        const Local l = here_time(now_s);
        for (int k = 0; k <= 7; k++) {
            std::tm d = l.tm;
            d.tm_mday += k;
            d.tm_hour = a.hour;
            d.tm_min = a.minute;
            d.tm_sec = 0;
            d.tm_isdst = -1;
            std::time_t when = std::mktime(&d);
            if (when == std::time_t(-1)) {
                continue;
            }
            std::tm check{};
            localtime_r(&when, &check);
            if (check.tm_hour != a.hour || check.tm_min != a.minute) {
                // The time falls in the spring-forward gap: it rings as the gap ends, the first minute after it.
                when = when / 60 * 60;
                for (int n = 0; n < 240; n++) {
                    const std::time_t earlier = when - 60;
                    std::tm e{};
                    localtime_r(&earlier, &e);
                    if (e.tm_gmtoff != check.tm_gmtoff) {
                        break;
                    }
                    when = earlier;
                }
                localtime_r(&when, &check);
            }
            if (when <= now_s) {
                continue;
            }
            if (a.days && !(a.days & day_bit(check.tm_wday))) {
                continue;
            }
            if (a.rung == ymd(check)) {
                continue;
            }
            return long(when);
        }
        return 0;
    }

    // The alarm that rings next: its index and time, or -1.
    int next_alarm(long& when) {
        when = 0;
        int best = -1;
        const std::time_t t = wall_s();
        for (size_t i = 0; i < alarms_.size(); i++) {
            const long w = next_ring(alarms_[i], t);
            if (w && (best < 0 || w < when)) {
                best = int(i), when = w;
            }
        }
        return best;
    }

    // "Today", "Tomorrow", "Friday" for a unix time in our own zone.
    std::string day_word(long when) {
        const std::time_t t = wall_s();
        const Local a = here_time(t), b = here_time(std::time_t(when));
        std::tm da = a.tm, db = b.tm;
        da.tm_hour = db.tm_hour = 12;
        da.tm_min = db.tm_min = da.tm_sec = db.tm_sec = 0;
        da.tm_isdst = db.tm_isdst = -1;
        const long days = std::lround(std::difftime(std::mktime(&db), std::mktime(&da)) / 86400);
        if (days == 0) {
            return tr("Today");
        }
        if (days == 1) {
            return tr("Tomorrow");
        }
        return tr(weekday_names[b.tm.tm_wday]);
    }

    // The long date in the owner's order (System > Date format): "30 November 2026", "November 30, 2026" or
    // "2026-11-30".
    std::string long_date(const std::tm& tm) const {
        const std::string day = std::to_string(tm.tm_mday), month = tr(month_names[tm.tm_mon]),
                          year = std::to_string(1900 + tm.tm_year);
        switch (date_order_) {
        case 1:
            return fill(tr("{month} {day}, {year}"), {{"{day}", day}, {"{month}", month}, {"{year}", year}});
        case 3: {
            char b[16];
            std::snprintf(b, sizeof(b), "%04d-%02d-%02d", 1900 + tm.tm_year, tm.tm_mon + 1, tm.tm_mday);
            return b;
        }
        default:
            return fill(tr("{day} {month} {year}"), {{"{day}", day}, {"{month}", month}, {"{year}", year}});
        }
    }

    int date_order_ = date_format();

    // ---- ringing -----------------------------------------------------------------------------------------------
    void start_ring(Ring kind, int alarm) {
        std::printf("ring: %s\n", kind == RingAlarm ? "alarm" : "timer");
        std::fflush(stdout);
        ringing_ = kind;
        ring_alarm_ = alarm;
        ring_since_ = mono_ms();
        next_chime_ = ring_since_;
        pulse_ = 0;
        drop_finger();
        haptic(Haptic::Hold);
        redraw();
    }

    // What a finger was turning or dragging is let go (its lift may never be seen: a ring or another page takes over).
    void drop_finger() {
        for (Dial* d : {&timer_dial_, &alarm_dial_}) {
            d->dragging = false;
            d->rest = 0;
        }
        dragging_list_ = alarm_touching_ = laps_touching_ = false;
        fling_ = 0;
    }

    void silence() {
        stop_sounds();
        voice_ = 0;
        rumble(0);
        rumble_until_ = 0;
    }

    void stop_ring(bool snooze) {
        silence();
        if (snooze && ringing_ == RingAlarm && ring_alarm_ >= 0 && ring_alarm_ < int(alarms_.size())) {
            alarms_[size_t(ring_alarm_)].snooze = wall_ms() / 1000 + snooze_minutes * 60;
            toast(tr("Snoozed for 9 minutes"), 0);
        }
        if (ringing_ == RingTimer) {
            timer_state_ = TimerIdle;
        }
        ringing_ = RingNone;
        ring_alarm_ = -1;
        haptic(Haptic::Back);
        save_soon();
        redraw();
        ring_next();
    }

    // Nobody answered: quiet, but it leaves a word.
    void give_up() {
        const Ring kind = ringing_;
        const int which = ring_alarm_;
        const long began = wall_ms() - (mono_ms() - ring_since_);
        silence();
        ringing_ = RingNone;
        ring_alarm_ = -1;
        if (kind == RingTimer) {
            timer_ended(began);
        } else if (which >= 0 && which < int(alarms_.size())) {
            miss(alarms_[size_t(which)]);
        }
        redraw();
        ring_next();
    }

    // What came due while something else rang, one after the other.
    void ring_next() {
        while (!ring_queue_.empty() && ringing_ == RingNone) {
            const int next = ring_queue_.front();
            ring_queue_.erase(ring_queue_.begin());
            if (next < 0) {
                start_ring(RingTimer, -1);
            } else if (next < int(alarms_.size())) {
                start_ring(RingAlarm, next);
            }
        }
    }

    Box ring_stop_box() const { return {24, 228, 592, 228}; }

    Box ring_second_box() const { return {24, 24, 592, 188}; }

    void ring_input(const kit::Input& in) {
        const auto& t = in.touch;
        if (in.pressed(Button::A) || in.pressed(Button::B) || (t.tap() && ring_stop_box().contains(t.x, t.y))) {
            stop_ring(false);
            return;
        }
        if (in.pressed(Button::X) || (t.tap() && ring_second_box().contains(t.x, t.y))) {
            if (ringing_ == RingAlarm) {
                stop_ring(true);
            } else {
                // The timer again for one more minute.
                silence();
                ringing_ = RingNone;
                timer_total_ = 60000;
                timer_end_ = mono_ms() + timer_total_;
                timer_state_ = TimerRunning;
                haptic(Haptic::Select);
                save_soon();
                redraw();
                ring_next();
            }
        }
    }

    // ---- pages -------------------------------------------------------------------------------------------------
    void go(int page) {
        if (page < 0 || page >= page_count) {
            haptic(Haptic::Edge);
            return;
        }
        if (page == page_) {
            return;
        }
        if (page_ == AlarmsPage) {
            missed_.clear(); // seen there
        }
        if (page_ == TimerPage) {
            ended_.clear();
        }
        page_ = page;
        show_focus_ = false;
        drop_finger();
        haptic(Haptic::Select);
        save_soon();
        redraw();
    }

    // Clock: the city cards and the alarm card take you to their pages.
    Box city_card(int i) const { return {24 + (i % 2) * 302, 92 + (i / 2) * 116, 290, 104}; }

    Box alarm_card() const { return world_box({24, 330, 436, 88}, {24, 330, 424, 88}, {180, 330, 436, 88}); }

    Box night_button() const { return world_box({472, 330, 144, 88}, {460, 330, 156, 88}, {24, 330, 144, 88}); }

    // Four places for cities; with more pinned, the fourth says how many more there are.
    int city_cards() const { return pinned_.size() > 4 ? 3 : 4; }

    void clock_input(const kit::Input& in) {
        const auto& t = in.touch;
        if (in.pressed(Button::Y)) {
            return set_night(true);
        }
        if (!t.tap()) {
            return;
        }
        if (night_button().contains(t.x, t.y)) {
            return set_night(true);
        }
        for (int i = 0; i < 4; i++) {
            if (city_card(i).contains(t.x, t.y)) {
                if (i < city_cards() && i < int(pinned_.size())) {
                    region_ = 0;
                    rebuild_rows();
                    focus_ = i;
                    scroll_to_focus(false);
                } else if (region_ != 0) {
                    region_ = 0, focus_ = -1, rebuild_rows();
                }
                haptic(Haptic::Key);
                go(WorldPage);
                return;
            }
        }
        if (alarm_card().contains(t.x, t.y)) {
            haptic(Haptic::Key);
            go(AlarmsPage);
        }
    }

    // ---- Nightstand --------------------------------------------------------------------------------------------
    // The face to sleep beside: big dim figures on black, the next alarm, nothing that moves each second. A tap or A
    // lights it for a few seconds; B (or Leave, lit) goes back. The screen is dimmed by what is drawn, the system's
    // brightness is left alone.
    static constexpr long night_lit_ms = 8000;

    Box night_leave_box() const { return {176, 372, 288, 64}; }

    bool night_lit() const { return night_lit_until_ != 0; }

    void set_night(bool on) {
        if (on == night_) {
            return;
        }
        night_ = on;
        night_lit_until_ = on ? mono_ms() + night_lit_ms : 0;
        haptic(on ? Haptic::Select : Haptic::Back);
        save_soon();
        redraw();
    }

    void night_input(const kit::Input& in) {
        const auto& t = in.touch;
        if (in.pressed(Button::B) || in.pressed(Button::Y) ||
            (t.tap() && night_lit() && night_leave_box().contains(t.x, t.y))) {
            return set_night(false);
        }
        if (t.tap() || in.pressed(Button::A) || in.pressed(Button::Start)) {
            night_lit_until_ = mono_ms() + night_lit_ms;
            haptic(Haptic::Key);
            redraw();
        }
    }

    // ---- World ---------------------------------------------------------------------------------------------------
    static constexpr int row_h = 56;

    Box region_track() const { return {16, 64, 608, 40}; }

    Box region_box(int i) const {
        const Box t = region_track();
        const int x0 = t.x + t.w * i / region_count, x1 = t.x + t.w * (i + 1) / region_count;
        return {x0, t.y, x1 - x0, t.h};
    }

    Box list_box() const { return {16, 112, 608, 368}; }

    void rebuild_rows() {
        rows_.clear();
        if (region_ == 0) {
            for (const auto& z : pinned_) {
                if (zone_index_.count(z)) {
                    rows_.push_back(zone_index_[z]);
                }
            }
        } else {
            for (size_t i = 0; i < zones_.size(); i++) {
                if (zones_[i].region == region_) {
                    rows_.push_back(int(i));
                }
            }
        }
        if (focus_ >= int(rows_.size())) {
            focus_ = int(rows_.size()) - 1;
        }
        clamp_scroll();
    }

    double max_scroll() const { return std::max(0.0, double(rows_.size()) * row_h - list_box().h); }

    void clamp_scroll() {
        scroll_ = std::clamp(scroll_, 0.0, max_scroll());
        scroll_target_ = std::clamp(scroll_target_, 0.0, max_scroll());
    }

    void scroll_to_focus(bool glide) {
        if (focus_ < 0) {
            return;
        }
        const double top = focus_ * double(row_h), view = list_box().h;
        if (top < scroll_target_) {
            scroll_target_ = top;
        }
        if (top + row_h > scroll_target_ + view) {
            scroll_target_ = top + row_h - view;
        }
        scroll_target_ = std::clamp(scroll_target_, 0.0, max_scroll());
        if (!glide || !animations()) {
            scroll_ = scroll_target_;
        }
    }

    bool pinned(const std::string& zone) const {
        return std::find(pinned_.begin(), pinned_.end(), zone) != pinned_.end();
    }

    void toggle_pin(int row) {
        if (row < 0 || row >= int(rows_.size())) {
            return;
        }
        const std::string& name = zones_[size_t(rows_[size_t(row)])].name;
        const std::string city = tr(zones_[size_t(rows_[size_t(row)])].city);
        if (pinned(name)) {
            pinned_.erase(std::remove(pinned_.begin(), pinned_.end(), name), pinned_.end());
            toast(fill(tr("{0} removed"), city), 0);
            haptic(Haptic::Back);
            if (region_ == 0) {
                rebuild_rows();
            }
        } else if (pinned_.size() >= size_t(max_cities)) {
            toast(tr("Eight cities is the most: remove one first"), 2);
            haptic(Haptic::Error);
        } else {
            pinned_.push_back(name);
            toast(fill(tr("{0} pinned"), city), 1);
            haptic(Haptic::Select);
        }
        save_soon();
        redraw();
    }

    void set_region(int r) {
        r = std::clamp(r, 0, region_count - 1);
        if (r == region_) {
            haptic(Haptic::Edge);
            return;
        }
        region_ = r;
        focus_ = -1;
        scroll_ = scroll_target_ = 0;
        fling_ = 0;
        rebuild_rows();
        haptic(Haptic::Select);
        save_soon();
        redraw();
    }

    Box pin_button(int row_top) const { return {list_box().x + list_box().w - 64, row_top, 64, row_h}; }

    void world_input(const kit::Input& in, double dt) {
        (void)dt;
        if (in.pressed(Button::Left)) {
            set_region(region_ - 1);
        }
        if (in.pressed(Button::Right)) {
            set_region(region_ + 1);
        }
        auto move = [&](int d) {
            if (rows_.empty()) {
                haptic(Haptic::Edge);
                return;
            }
            const int next =
                std::clamp(focus_ < 0 ? (d > 0 ? 0 : int(rows_.size()) - 1) : focus_ + d, 0, int(rows_.size()) - 1);
            haptic(next == focus_ ? Haptic::Edge : Haptic::Tick);
            focus_ = next;
            show_focus_ = true;
            scroll_to_focus(true);
            redraw();
        };
        if (in.pressed(Button::Up)) {
            move(-1);
        }
        if (in.pressed(Button::Down)) {
            move(1);
        }
        if (in.pressed(Button::A) && focus_ >= 0) {
            toggle_pin(focus_);
        }
        if (in.pressed(Button::B) && focus_ >= 0) {
            focus_ = -1;
            haptic(Haptic::Back);
            redraw();
        }

        const auto& t = in.touch;
        const Box lb = list_box();
        if (t.began && lb.contains(t.start_x, t.start_y)) {
            dragging_list_ = true;
            drag_from_ = scroll_;
            fling_ = 0;
            drag_last_y_ = t.start_y;
            drag_last_ms_ = now();
            show_focus_ = false;
        }
        if (dragging_list_ && t.down && t.moved) {
            scroll_ = scroll_target_ = std::clamp(drag_from_ - (t.y - t.start_y), 0.0, max_scroll());
            const uint32_t ms = now();
            if (ms > drag_last_ms_) {
                const double v = -(t.y - drag_last_y_) * 1000.0 / double(ms - drag_last_ms_);
                fling_ = fling_ * .4 + v * .6;
            }
            drag_last_y_ = t.y;
            drag_last_ms_ = ms;
            redraw(Screen::Bottom);
        }
        if (t.ended) {
            if (dragging_list_ && t.moved) {
                if (now() - drag_last_ms_ > 80 || !animations()) {
                    fling_ = 0;
                }
            } else if (dragging_list_ && t.tap()) {
                fling_ = 0;
                const int row = int((t.y - lb.y + scroll_) / row_h);
                if (row >= 0 && row < int(rows_.size())) {
                    const int top = lb.y + row * row_h - int(scroll_);
                    if (pin_button(top).contains(t.x, t.y)) {
                        toggle_pin(row);
                    } else {
                        focus_ = row;
                        haptic(Haptic::Key);
                        redraw();
                    }
                }
            } else if (t.tap() && region_track().contains(t.x, t.y)) {
                for (int i = 0; i < region_count; i++) {
                    if (region_box(i).contains(t.x, t.y)) {
                        set_region(i);
                    }
                }
            }
            dragging_list_ = false;
        }
    }

    // The zone the top panel describes: the chosen row, else the first pinned city, else our own.
    int shown_zone() const {
        if (focus_ >= 0 && focus_ < int(rows_.size())) {
            return rows_[size_t(focus_)];
        }
        for (const auto& z : pinned_) {
            if (zone_index_.count(z)) {
                return zone_index_.at(z);
            }
        }
        return zone_index_.count(here_) ? zone_index_.at(here_) : -1;
    }

    // ---- Undo ----------------------------------------------------------------------------------------------------
    // For a few seconds after a reset the Reset button says Undo; a deleted alarm has an Undo beside New alarm.
    static constexpr long undo_ms = 6000;

    bool can_undo(UndoKind kind) const { return undo_ == kind && mono_ms() < undo_until_; }

    void offer_undo(UndoKind kind) {
        undo_ = kind;
        undo_until_ = mono_ms() + undo_ms;
    }

    void take_back() {
        const UndoKind kind = undo_;
        undo_ = UndoNone;
        if (kind == UndoTimer) {
            timer_state_ = undo_timer_state_;
            timer_end_ = undo_timer_end_, timer_left_ = undo_timer_left_, timer_total_ = undo_timer_total_;
            last_timer_second_ = -1;
        } else if (kind == UndoLaps) {
            sw_acc_ = undo_acc_;
            laps_ = undo_laps_;
        } else if (kind == UndoAlarm && alarms_.size() < size_t(max_alarms)) {
            const auto at = std::upper_bound(alarms_.begin(), alarms_.end(), undo_alarm_, earlier);
            alarm_focus_ = int(at - alarms_.begin());
            alarms_.insert(at, undo_alarm_);
            scroll_alarm_focus();
        }
        haptic(Haptic::Select);
        save_soon();
        redraw();
    }

    // The alarms' order: by the time of day.
    static bool earlier(const Alarm& a, const Alarm& b) { return a.hour * 60 + a.minute < b.hour * 60 + b.minute; }

    // ---- Timer ---------------------------------------------------------------------------------------------------
    Box timer_card(int field) const { return {410, 70 + field * 104, 206, 94}; }

    Box timer_start_box() const { return {410, 290, 206, 64}; }

    Box timer_reset_box() const { return {410, 366, 206, 64}; }

    long timer_set_ms() const { return (timer_min_ * 60L + timer_sec_) * 1000; }

    long timer_left_ms() const {
        switch (timer_state_) {
        case TimerRunning:
            return std::max(0L, timer_end_ - mono_ms());
        case TimerPaused:
            return timer_left_;
        case TimerDone:
            return 0;
        default:
            return timer_set_ms();
        }
    }

    bool timer_turn(int dir) {
        if (timer_state_ == TimerRunning || timer_state_ == TimerPaused) {
            return false;
        }
        timer_state_ = TimerIdle;
        ended_.clear();
        if (timer_field_ == 0) {
            const int v = timer_min_ + dir;
            if (v < 0 || v > 99) {
                return false;
            }
            timer_min_ = v;
        } else {
            int v = timer_sec_ + dir;
            if (v > 59) {
                if (timer_min_ >= 99) {
                    return false;
                }
                timer_min_++, v = 0;
            } else if (v < 0) {
                if (timer_min_ <= 0) {
                    return false;
                }
                timer_min_--, v = 59;
            }
            timer_sec_ = v;
        }
        save_soon();
        redraw();
        return true;
    }

    void timer_field(int f) {
        if (f == timer_field_) {
            return;
        }
        timer_field_ = f;
        timer_dial_.aim(f ? timer_sec_ : timer_min_);
        haptic(Haptic::Tick);
        redraw(Screen::Bottom);
    }

    // The running timer's end as wall time, for "Ends at".
    long timer_end_wall() const { return wall_ms() + (timer_end_ - mono_ms()); }

    void timer_start_pause() {
        const long ms = mono_ms();
        timer_press_[0] = 1;
        ended_.clear();
        if (undo_ == UndoTimer) {
            undo_ = UndoNone; // a new run: the one before is gone
        }
        timer_dial_.dragging = false;
        if (timer_state_ == TimerRunning) {
            timer_left_ = std::max(0L, timer_end_ - ms);
            timer_state_ = TimerPaused;
            haptic(Haptic::Key);
        } else if (timer_state_ == TimerPaused) {
            timer_end_ = ms + timer_left_;
            timer_state_ = TimerRunning;
            haptic(Haptic::Key);
        } else {
            if (timer_set_ms() <= 0) {
                toast(tr("Turn the dial to set a time"), 2);
                haptic(Haptic::Error);
                redraw(Screen::Bottom);
                return;
            }
            timer_total_ = timer_set_ms();
            timer_end_ = ms + timer_total_;
            timer_state_ = TimerRunning;
            haptic(Haptic::Select);
            // The time leaves the readout and lands in the ring above.
            timer_flying_ = true;
            kit::Flight f;
            f.from_screen = Screen::Bottom;
            f.from = {timer_card(0).x, timer_card(0).y, timer_card(0).w,
                      timer_card(1).y + timer_card(1).h - timer_card(0).y};
            f.to = {150, 190, 340, 120};
            f.arc = -50;
            f.seconds = .5;
            const std::string text = timer_text(timer_total_);
            f.draw = [this, text](Canvas& c, const Box& at, double t) {
                draw_flying_time(c, at, text, t);
            };
            f.landed = [this] {
                timer_flying_ = false;
                haptic(Haptic::Tick);
                redraw(Screen::Top);
            };
            fly(f);
        }
        last_timer_second_ = -1;
        save_soon();
        redraw();
    }

    void timer_reset() {
        timer_press_[1] = 1;
        if (timer_state_ == TimerIdle && can_undo(UndoTimer)) {
            return take_back();
        }
        if (timer_state_ == TimerIdle) {
            haptic(Haptic::Edge);
            redraw(Screen::Bottom);
            return;
        }
        undo_timer_state_ = timer_state_;
        undo_timer_end_ = timer_end_, undo_timer_left_ = timer_left_, undo_timer_total_ = timer_total_;
        offer_undo(UndoTimer);
        timer_state_ = TimerIdle;
        timer_flying_ = false;
        haptic(Haptic::Back);
        save_soon();
        redraw();
    }

    void timer_input(const kit::Input& in) {
        if (in.pressed(Button::Left)) {
            timer_field(0);
        }
        if (in.pressed(Button::Right)) {
            timer_field(1);
        }
        auto turn = [&](int d) {
            if (timer_turn(d)) {
                timer_dial_.target += double(d) / timer_dial_.per_turn;
                haptic(Haptic::Detent);
            } else {
                haptic(timer_state_ == TimerIdle ? Haptic::Edge : Haptic::Error);
            }
            show_focus_ = true;
        };
        if (in.pressed(Button::Up)) {
            turn(1);
        }
        if (in.pressed(Button::Down)) {
            turn(-1);
        }
        if (in.pressed(Button::A) || in.pressed(Button::Start)) {
            timer_start_pause();
        }
        if (in.pressed(Button::X)) {
            timer_reset();
        }
        const auto& t = in.touch;
        const bool locked = timer_state_ == TimerRunning || timer_state_ == TimerPaused;
        if (!locked) {
            dial_touch(
                timer_dial_, in, [this](int d) { return timer_turn(d); },
                [this](int v) {
                    if (timer_field_ == 0) {
                        timer_min_ = v;
                    } else {
                        timer_sec_ = v;
                    }
                    timer_state_ = TimerIdle;
                    ended_.clear();
                    save_soon();
                });
        } else if (t.tap() && timer_dial_.hit(t.x, t.y)) {
            toast(tr("Pause and reset to set a new time"), 0);
            haptic(Haptic::Error);
        }
        if (t.tap()) {
            if (timer_card(0).contains(t.x, t.y)) {
                timer_field(0), show_focus_ = false;
            }
            if (timer_card(1).contains(t.x, t.y)) {
                timer_field(1), show_focus_ = false;
            }
            if (timer_start_box().contains(t.x, t.y)) {
                timer_start_pause();
            }
            if (timer_reset_box().contains(t.x, t.y)) {
                timer_reset();
            }
        }
    }

    // A finger turning a dial: each detent calls step(+1/-1) (false: it would not go further), a tap on the scale
    // sets the value at that angle.
    void dial_touch(Dial& d, const kit::Input& in, const std::function<bool(int)>& step,
                    const std::function<void(int)>& set) {
        const auto& t = in.touch;
        if (t.began && d.hit(t.start_x, t.start_y) && !tab_track().contains(t.start_x, t.start_y)) {
            d.dragging = true;
            d.edge_told = false;
            d.last = d.angle(t.start_x, t.start_y);
            d.rest = 0;
            d.lx = t.start_x, d.ly = t.start_y;
            show_focus_ = false;
        }
        if (d.dragging && t.down && (t.x != d.lx || t.y != d.ly)) {
            d.lx = t.x, d.ly = t.y;
            // Near the centre the angle jumps with every pixel: the knob is turned towards its rim. The turn counts
            // from where the finger came down, once it has clearly moved.
            if (d.distance(t.x, t.y) > 30 && t.moved) {
                const double a = d.angle(t.x, t.y);
                double delta = a - d.last;
                if (delta > .5) {
                    delta -= 1;
                }
                if (delta < -.5) {
                    delta += 1;
                }
                d.last = a;
                d.rest += delta;
                const double one = 1.0 / d.per_turn;
                while (d.rest >= one || d.rest <= -one) {
                    const int dir = d.rest > 0 ? 1 : -1;
                    if (step(dir)) {
                        d.target += dir * one;
                        d.rest -= dir * one;
                        haptic(Haptic::Detent);
                    } else {
                        d.rest = 0;
                        if (!d.edge_told) {
                            haptic(Haptic::Edge), d.edge_told = true;
                        }
                    }
                }
                d.shown = d.target + d.rest;
                redraw();
            }
        }
        if (t.ended && d.dragging) {
            d.dragging = false;
            d.rest = 0;
            if (t.tap() && d.on_scale(t.x, t.y)) {
                const int v = int(std::lround(d.angle(t.x, t.y) * d.per_turn)) % d.per_turn;
                set(v);
                d.aim(v);
                haptic(Haptic::Key);
                redraw();
            }
        }
    }

    // ---- Stopwatch -----------------------------------------------------------------------------------------------
    struct Round {
        double cx, cy, r;

        bool contains(int x, int y) const { return std::hypot(x - cx, y - cy) <= r + 6; }

        Box box() const { return {int(cx - r), int(cy - r), int(2 * r), int(2 * r)}; }
    };

    Round sw_button(int i) const {
        if (i == 1) {
            return {320, 250, 108};
        }
        return {i == 0 ? 112.0 : 528.0, 250, 76};
    }

    long sw_elapsed() const { return sw_running_ ? mono_ms() - sw_start_ : sw_acc_; }

    void sw_start_stop() {
        const long ms = mono_ms();
        sw_press_[1] = 1;
        if (undo_ == UndoLaps) {
            undo_ = UndoNone;
        }
        if (sw_running_) {
            sw_acc_ = ms - sw_start_;
            sw_running_ = false;
            haptic(Haptic::Key);
        } else {
            sw_start_ = ms - sw_acc_;
            sw_running_ = true;
            haptic(Haptic::Select);
        }
        save_soon();
        redraw();
    }

    void sw_lap() {
        sw_press_[0] = 1;
        if (!sw_running_) {
            haptic(Haptic::Edge);
            redraw(Screen::Bottom);
            return;
        }
        if (laps_.size() >= size_t(max_laps)) {
            toast(tr("That is 99 laps: reset to start again"), 2);
            haptic(Haptic::Error);
            return;
        }
        const long total = sw_elapsed();
        const long split = total - (laps_.empty() ? 0 : laps_.back());
        laps_.push_back(total);
        hidden_laps_++;
        laps_scroll_ = 0; // the newest lap lands at the top, in view
        haptic(Haptic::Key);
        // The lap leaves the button, crosses the hinge and drops onto the list as its newest row.
        const int number = int(laps_.size());
        kit::Flight f;
        f.from_screen = Screen::Bottom;
        f.from = sw_button(0).box();
        f.from = {f.from.x - 20, f.from.y + 40, f.from.w + 40, 64};
        f.to = lap_row_box(0);
        f.arc = 40;
        f.seconds = .46;
        const std::string text = tr("Lap") + " " + std::to_string(number) + "   " + stopwatch_text(split);
        f.draw = [this, text](Canvas& c, const Box& at, double t) {
            draw_chip(c, at, text, t);
        };
        f.landed = [this] {
            hidden_laps_ = std::max(0, hidden_laps_ - 1);
            lap_arrive_ = 1;
            haptic(Haptic::Tick);
            redraw(); // the fifth lap brings the arrows below
        };
        fly(f);
        save_soon();
        redraw();
    }

    void sw_reset() {
        sw_press_[2] = 1;
        if (!sw_running_ && can_undo(UndoLaps)) {
            return take_back();
        }
        if (sw_running_ || (sw_acc_ == 0 && laps_.empty())) {
            haptic(Haptic::Edge);
            redraw(Screen::Bottom);
            return;
        }
        undo_acc_ = sw_acc_, undo_laps_ = laps_;
        offer_undo(UndoLaps);
        sw_acc_ = 0;
        laps_scroll_ = 0;
        laps_.clear();
        hidden_laps_ = 0;
        haptic(Haptic::Back);
        save_soon();
        redraw();
    }

    // The laps above show four rows; Up/Down, the arrows over the buttons or a finger drawn up or down either screen
    // scroll the older ones into view.
    static constexpr int laps_visible = 4;
    bool laps_touching_ = false;
    int laps_from_ = 0; // the scroll as the finger came down

    int laps_most() const { return std::max(0, int(laps_.size()) - hidden_laps_ - laps_visible); }

    Box laps_arrow(int i) const { return {236 + i * 88, 66, 80, 56}; } // 0 newer, 1 older

    void drag_laps(const kit::Input::Touch& t) {
        if (t.began) {
            laps_touching_ = laps_most() > 0 && !tab_track().contains(t.start_x, t.start_y);
            laps_from_ = laps_scroll_;
        }
        if (laps_touching_ && t.moved) {
            const int next = std::clamp(laps_from_ + (t.start_y - t.y) / lap_h, 0, laps_most());
            if (next != laps_scroll_) {
                laps_scroll_ = next;
                haptic(Haptic::Tick);
                redraw();
            }
        }
        if (t.ended) {
            laps_touching_ = false;
        }
    }

    void scroll_laps(int d) {
        const int next = std::clamp(laps_scroll_ + d, 0, laps_most());
        haptic(next == laps_scroll_ ? Haptic::Edge : Haptic::Tick);
        laps_scroll_ = next;
        redraw();
    }

    void stopwatch_input(const kit::Input& in) {
        if (in.pressed(Button::Down)) {
            scroll_laps(1);
        }
        if (in.pressed(Button::Up)) {
            scroll_laps(-1);
        }
        if (in.pressed(Button::A) || in.pressed(Button::Start)) {
            sw_start_stop();
        }
        if (in.pressed(Button::Y)) {
            sw_lap();
        }
        if (in.pressed(Button::X)) {
            sw_reset();
        }
        const auto& t = in.touch;
        drag_laps(in.top_touch.began || in.top_touch.down || in.top_touch.ended ? in.top_touch : t);
        if (t.tap() && laps_most() > 0) {
            for (int i = 0; i < 2; i++) {
                if (laps_arrow(i).contains(t.x, t.y)) {
                    return scroll_laps(i ? 1 : -1);
                }
            }
        }
        if (t.began) {
            for (int i = 0; i < 3; i++) {
                if (sw_button(i).contains(t.start_x, t.start_y)) {
                    sw_press_[i] = 1, redraw(Screen::Bottom);
                }
            }
        }
        if (t.tap()) {
            if (sw_button(0).contains(t.x, t.y)) {
                sw_lap();
            }
            if (sw_button(1).contains(t.x, t.y)) {
                sw_start_stop();
            }
            if (sw_button(2).contains(t.x, t.y)) {
                sw_reset();
            }
        }
    }

    Box laps_box() const { return {24, 214, 592, 230}; }

    static constexpr int lap_h = 40;

    Box lap_row_box(int i) const {
        return {laps_box().x + 12, laps_box().y + 34 + i * lap_h, laps_box().w - 24, lap_h - 4};
    }

    // ---- Alarms --------------------------------------------------------------------------------------------------
    static constexpr int alarm_row_h = 80;

    // The list scrolls under its own clip; the New button sits below it, never over a row.
    Box alarm_list_box() const { return {16, 62, 608, 340}; }

    Box alarm_new_box() const { return {176, 412, 288, 56}; }

    Box alarm_undo_box() const { return {472, 412, 152, 56}; }

    Box alarm_row(int i) const {
        return {alarm_list_box().x + 8,
                alarm_list_box().y + 4 + i * alarm_row_h - int(std::lround(alarm_list_.offset())),
                alarm_list_box().w - 16, alarm_row_h - 10};
    }

    int alarm_scroll_max() const { return std::max(0, int(alarms_.size()) * alarm_row_h + 4 - alarm_list_box().h); }

    Box alarm_toggle(const Box& row) const { return {row.x + row.w - 96, row.y, 96, row.h}; }

    // The editor.
    Box edit_cancel_box() const { return {16, 10, 132, 44}; }

    Box edit_save_box() const { return {492, 10, 132, 44}; }

    Box edit_field_box(int f) const { return {360 + f * 132, 72, 124, 108}; }

    Box edit_delete_box() const { return {392, 318, 192, 56}; }

    Box day_chip(int i) const {
        const int w = (592 - 6 * 8) / 7;
        return {24 + i * (w + 8), 414, w, 54};
    }

    void scroll_alarm_focus() {
        alarm_list_.max = alarm_scroll_max();
        const int top = alarm_focus_ * alarm_row_h, view = alarm_list_box().h - 8;
        int target = alarm_list_.scroll;
        if (top < target) {
            target = top;
        }
        if (top + alarm_row_h > target + view) {
            target = top + alarm_row_h - view;
        }
        alarm_list_.to(target, now(), animations());
    }

    void toggle_alarm(int i) {
        if (i < 0 || i >= int(alarms_.size())) {
            return;
        }
        Alarm& a = alarms_[size_t(i)];
        a.on = !(a.on || a.snooze); // the switch shows a snoozed one-time alarm as on
        a.snooze = 0;
        a.rung = 0;
        haptic(a.on ? Haptic::Select : Haptic::Back);
        if (a.on) {
            const long when = next_ring(a, wall_s());
            if (when) {
                toast(tr("Rings") + " " + until_text(when - long(wall_s())), 0);
            }
        }
        save_soon();
        redraw();
    }

    void open_editor(int i) {
        if (i < 0 && alarms_.size() >= size_t(max_alarms)) {
            toast(tr("Twelve alarms is the most: delete one first"), 2);
            haptic(Haptic::Error);
            return;
        }
        edit_ = i;
        if (i >= 0) {
            draft_ = alarms_[size_t(i)];
        } else {
            draft_ = Alarm{};
            const Local l = here_time(wall_s());
            // A new alarm starts at the next whole hour, a sensible place to turn from.
            draft_.hour = (l.tm.tm_hour + 1) % 24;
            draft_.minute = 0;
        }
        edit_field_ = 0;
        edit_day_ = -1;
        alarm_dial_.per_turn = hour_turn();
        alarm_dial_.target = 0;
        alarm_dial_.aim(dial_hour());
        alarm_dial_.shown = alarm_dial_.target;
        haptic(Haptic::Select);
        redraw();
    }

    // With the 12-hour clock the hour dial has twelve steps and AM/PM is a switch of its own.
    bool twelve() const { return look().twelve_hour; }

    int hour_turn() const { return twelve() ? 12 : 24; }

    int dial_hour() const { return twelve() ? draft_.hour % 12 : draft_.hour; }

    Box edit_ampm_box(int i) const { return {360 + i * 132, 190, 124, 46}; }

    void set_pm(bool pm) {
        if (pm == (draft_.hour >= 12)) {
            return;
        }
        draft_.hour = draft_.hour % 12 + (pm ? 12 : 0);
        haptic(Haptic::Tick);
        redraw();
    }

    void edit_field(int f) {
        if (f == edit_field_) {
            return;
        }
        edit_field_ = f;
        alarm_dial_.per_turn = f ? 60 : hour_turn();
        alarm_dial_.target = alarm_dial_.shown = 0;
        alarm_dial_.aim(f ? draft_.minute : dial_hour());
        alarm_dial_.shown = alarm_dial_.target;
        haptic(Haptic::Tick);
        redraw();
    }

    bool edit_turn(int dir) {
        if (edit_field_ == 0) {
            if (twelve()) {
                draft_.hour = (draft_.hour % 12 + dir + 12) % 12 + (draft_.hour >= 12 ? 12 : 0);
            } else {
                draft_.hour = (draft_.hour + dir + 24) % 24;
            }
        } else {
            draft_.minute += dir;
            if (draft_.minute > 59) {
                draft_.minute = 0, draft_.hour = (draft_.hour + 1) % 24;
            }
            if (draft_.minute < 0) {
                draft_.minute = 59, draft_.hour = (draft_.hour + 23) % 24;
            }
        }
        redraw();
        return true;
    }

    void close_editor(bool keep) {
        if (keep) {
            draft_.on = true;
            draft_.snooze = 0;
            draft_.rung = 0;
            int index = edit_;
            if (edit_ >= 0) {
                alarms_[size_t(edit_)] = draft_;
            } else {
                alarms_.push_back(draft_), index = int(alarms_.size()) - 1;
            }
            // Kept in the order of the day; the focus follows the one just saved.
            const std::string saved = alarm_item(alarms_[size_t(index)]);
            std::stable_sort(alarms_.begin(), alarms_.end(), earlier);
            for (size_t i = 0; i < alarms_.size(); i++) {
                if (alarm_item(alarms_[i]) == saved) {
                    index = int(i);
                }
            }
            alarm_focus_ = index;
            scroll_alarm_focus();
            const long when = next_ring(draft_, wall_s());
            // The time flies up from the readout to the big numbers above.
            alarm_flying_ = true;
            kit::Flight f;
            f.from = {edit_field_box(0).x, edit_field_box(0).y,
                      edit_field_box(1).x + edit_field_box(1).w - edit_field_box(0).x, edit_field_box(0).h};
            f.to = {170, 110, 300, 110};
            f.arc = -40;
            f.seconds = .46;
            const std::string text = clock_text(draft_.hour, draft_.minute, look().twelve_hour);
            f.draw = [this, text](Canvas& c, const Box& at, double t) {
                draw_flying_time(c, at, text, t);
            };
            f.landed = [this] {
                alarm_flying_ = false;
                haptic(Haptic::Tick);
                redraw(Screen::Top);
            };
            fly(f);
            if (when) {
                toast(tr("Alarm set") + ", " + tr("rings") + " " + until_text(when - long(wall_s())), 1);
            }
            haptic(Haptic::Select);
        } else {
            haptic(Haptic::Back);
        }
        edit_ = -2;
        save_soon();
        redraw();
    }

    void delete_alarm() {
        if (edit_ < 0) {
            return;
        }
        undo_alarm_ = alarms_[size_t(edit_)];
        offer_undo(UndoAlarm);
        alarms_.erase(alarms_.begin() + edit_);
        edit_ = -2;
        alarm_focus_ = std::clamp(alarm_focus_, 0, std::max(0, int(alarms_.size()) - 1));
        toast(tr("Alarm deleted"), 0);
        haptic(Haptic::Back);
        save_soon();
        redraw();
    }

    void alarms_input(const kit::Input& in) {
        const auto& t = in.touch;
        if (editing()) {
            // Left and Right walk from the hour over the minute to the seven days; Up and Down turn the dial, or put
            // the day on and off.
            auto walk = [&](int d) {
                const int at = edit_day_ >= 0 ? edit_day_ + 2 : edit_field_, next = std::clamp(at + d, 0, 8);
                if (next == at) {
                    return haptic(Haptic::Edge);
                }
                edit_day_ = next - 2 >= 0 ? next - 2 : -1;
                if (next < 2 && next != edit_field_) {
                    return edit_field(next);
                }
                haptic(Haptic::Tick);
                redraw();
            };
            if (in.pressed(Button::Left)) {
                walk(-1);
            }
            if (in.pressed(Button::Right)) {
                walk(1);
            }
            if (t.began) {
                edit_day_ = -1, redraw(Screen::Bottom);
            }
            auto turn = [&](int d) {
                if (edit_day_ >= 0) {
                    const int bit = 1 << edit_day_;
                    haptic(((draft_.days & bit) != 0) == (d > 0) ? Haptic::Edge : d > 0 ? Haptic::On : Haptic::Off);
                    draft_.days = d > 0 ? draft_.days | bit : draft_.days & ~bit;
                    return redraw();
                }
                edit_turn(d);
                alarm_dial_.target += double(d) / alarm_dial_.per_turn;
                haptic(Haptic::Detent);
            };
            if (in.pressed(Button::Up)) {
                turn(1);
            }
            if (in.pressed(Button::Down)) {
                turn(-1);
            }
            if (in.pressed(Button::Y)) {
                // Once, weekdays, every day, weekends: the usual repeats, one press each.
                static const int presets[] = {0, 0x1f, 0x7f, 0x60};
                int i = 0;
                for (int k = 0; k < 4; k++) {
                    if (presets[k] == draft_.days) {
                        i = k + 1;
                    }
                }
                draft_.days = presets[i % 4];
                haptic(Haptic::Tick);
                redraw();
            }
            if (in.pressed(Button::X) && edit_ >= 0) {
                delete_alarm();
                return;
            }
            if (in.pressed(Button::A) || in.pressed(Button::Start)) {
                close_editor(true);
                return;
            }
            if (in.pressed(Button::B)) {
                close_editor(false);
                return;
            }
            if (in.pressed(Button::Select) && twelve()) {
                set_pm(draft_.hour < 12);
            }
            dial_touch(
                alarm_dial_, in, [this](int d) { return edit_turn(d); },
                [this](int v) {
                    if (edit_field_ == 1) {
                        draft_.minute = v;
                    } else if (twelve()) {
                        draft_.hour = v % 12 + (draft_.hour >= 12 ? 12 : 0);
                    } else {
                        draft_.hour = v;
                    }
                });
            if (t.tap()) {
                if (edit_cancel_box().contains(t.x, t.y)) {
                    close_editor(false);
                } else if (edit_save_box().contains(t.x, t.y)) {
                    close_editor(true);
                } else if (edit_ >= 0 && edit_delete_box().contains(t.x, t.y)) {
                    delete_alarm();
                } else if (twelve() && edit_ampm_box(0).contains(t.x, t.y)) {
                    set_pm(false);
                } else if (twelve() && edit_ampm_box(1).contains(t.x, t.y)) {
                    set_pm(true);
                } else {
                    for (int f = 0; f < 2; f++) {
                        if (edit_field_box(f).contains(t.x, t.y)) {
                            edit_field(f);
                        }
                    }
                    for (int i = 0; i < 7; i++) {
                        if (day_chip(i).contains(t.x, t.y)) {
                            draft_.days ^= 1 << i;
                            haptic(Haptic::Tick);
                            redraw();
                        }
                    }
                }
            }
            return;
        }
        const int n = int(alarms_.size());
        auto move = [&](int d) {
            if (!n) {
                return void(haptic(Haptic::Edge));
            }
            const int next = std::clamp(alarm_focus_ + d, 0, n - 1);
            haptic(next == alarm_focus_ && show_focus_ ? Haptic::Edge : Haptic::Tick);
            alarm_focus_ = next;
            show_focus_ = true;
            scroll_alarm_focus();
            redraw(Screen::Bottom);
        };
        if (in.pressed(Button::Up)) {
            move(-1);
        }
        if (in.pressed(Button::Down)) {
            move(1);
        }
        if (in.pressed(Button::A) && n) {
            open_editor(std::clamp(alarm_focus_, 0, n - 1));
        }
        if (in.pressed(Button::Y) && n) {
            toggle_alarm(std::clamp(alarm_focus_, 0, n - 1));
        }
        if (in.pressed(Button::X)) {
            open_editor(-1);
        }
        if (can_undo(UndoAlarm) && (in.pressed(Button::Select) || (t.tap() && alarm_undo_box().contains(t.x, t.y)))) {
            return take_back();
        }
        // The list follows a finger that came down on it (a flick coasts, the ends give); a tap still picks a row.
        alarm_list_.max = alarm_scroll_max();
        if (t.began) {
            alarm_touching_ = alarm_list_box().contains(t.start_x, t.start_y);
        }
        bool dragged = false;
        if (alarm_touching_) {
            dragged = alarm_list_.touch(in, now()) || t.moved;
            if (dragged) {
                show_focus_ = false, redraw(Screen::Bottom);
            }
        }
        if (alarm_list_.step(now())) {
            animate(), redraw(Screen::Bottom);
        }
        if (t.tap()) {
            show_focus_ = false;
            if (alarm_new_box().contains(t.x, t.y)) {
                open_editor(-1);
            } else if (alarm_list_box().contains(t.x, t.y) && alarm_touching_) {
                for (int i = 0; i < n; i++) {
                    const Box r = alarm_row(i);
                    if (!r.contains(t.x, t.y)) {
                        continue;
                    }
                    alarm_focus_ = i;
                    if (alarm_toggle(r).contains(t.x, t.y)) {
                        toggle_alarm(i);
                    } else {
                        open_editor(i);
                    }
                    break;
                }
            }
        }
        if (t.ended) {
            alarm_touching_ = false;
        }
    }

    // ---- motion --------------------------------------------------------------------------------------------------
    void motion(double dt) {
        bool top = false, bottom = false;
        auto glide = [&](double& v, double target, double tau, double settle, bool& dirty) {
            if (v == target) {
                return;
            }
            if (!animations()) {
                v = target;
            } else {
                kit::approach(v, target, dt, tau, settle);
            }
            dirty = true;
        };
        glide(tab_, page_, .06, .01, bottom);
        glide(region_shown_, region_, .06, .01, bottom);
        for (Dial* d : {&timer_dial_, &alarm_dial_}) {
            if (!d->dragging) {
                glide(d->shown, d->target, .05, .0005, bottom);
            }
        }
        if (fling_ != 0 && !dragging_list_) {
            scroll_ += fling_ * dt;
            fling_ *= std::exp(-dt * 4);
            if (std::abs(fling_) < 30 || scroll_ <= 0 || scroll_ >= max_scroll()) {
                fling_ = 0;
            }
            scroll_target_ = scroll_ = std::clamp(scroll_, 0.0, max_scroll());
            bottom = true;
        } else if (!dragging_list_) {
            glide(scroll_, scroll_target_, .07, .5, bottom);
        }
        for (auto* p : {&timer_press_[0], &timer_press_[1], &sw_press_[0], &sw_press_[1], &sw_press_[2]}) {
            glide(*p, 0, .08, .02, bottom);
        }
        glide(lap_arrive_, 0, .09, .01, top);
        if (ringing_ != RingNone) {
            pulse_ += dt;
            top = bottom = true;
        }
        if (top) {
            redraw(Screen::Top);
        }
        if (bottom) {
            redraw(Screen::Bottom);
        }
        if ((top || bottom) && ringing_ == RingNone) {
            animate();
        }
    }

    // ---- drawing -------------------------------------------------------------------------------------------------
    void header(Canvas& c, const std::string& left, const std::string& right_chip = "") const {
        const auto& l = look();
        kit::text(c, font(), 24, font().centred(16, 24), left, 16, l.muted);
        if (!right_chip.empty()) {
            const int w = font().measure(right_chip, 16) + 24;
            play::chip(c, l, font(), 616 - w, 24, right_chip, false);
        }
    }

    void tabs(Canvas& c) const {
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
            // A long word in some languages (Stoppeklokke, Sekuntikello) steps down a size before it is cut.
            const std::string word = tr(tab_names[i]);
            const int size = font().measure(word, 20) > b.w - 10 ? 16 : 20;
            const std::string name = font().fit(word, size, b.w - 10);
            kit::text(c, font(), b.x + b.w / 2, font().centred(size, b.y + b.h / 2), name, size, ink, 0);
        }
    }

    void draw_chip(Canvas& c, const Box& at, const std::string& text, double t) const {
        const auto& l = look();
        const int r = std::min(at.h / 2, 18);
        play::soft_round(c, at.x, at.y + 4, at.w, at.h, r, l.shadow(), l.dark ? 90 : 40);
        play::glossy(c, at.x, at.y, at.w, at.h, r, l.accent);
        const int size = at.h >= 52 ? 24 : 20;
        const std::string s = font().fit(text, size, std::max(10, at.w - 16));
        kit::text(c, font(), at.x + at.w / 2, font().centred(size, at.y + at.h / 2), s, size, l.on_accent, 0,
                  int(255 * std::min(1.0, .4 + t * 3)));
    }

    void draw_flying_time(Canvas& c, const Box& at, const std::string& text, double t) const {
        const auto& l = look();
        const int r = std::min(at.h / 2, 24);
        play::soft_round(c, at.x, at.y + 5, at.w, at.h, r, l.shadow(), l.dark ? 90 : 40);
        play::glossy(c, at.x, at.y, at.w, at.h, r, l.accent);
        const double h = std::min(at.h * .56, at.w / (Numerals::measure(text, 1) + .3));
        Numerals::draw(c, at.x + at.w / 2.0, at.y + (at.h - h) / 2, h, text, l.on_accent, 0);
        (void)t;
    }

    // A wide glossy button with its label.
    void button(Canvas& c, const Box& b, const std::string& label, bool primary, double press, bool enabled = true,
                Rgb fill_override = {0, 0, 0}, bool use_override = false) const {
        const auto& l = look();
        Rgb fill = primary ? l.accent : play::mix(l.panel, l.line, l.dark ? 90 : 40);
        if (use_override) {
            fill = fill_override;
        }
        if (!enabled) {
            fill = play::mix(fill, l.background, 150);
        }
        play::raised(c, l, b.x, b.y, b.w, b.h, std::min(b.h / 2, 18), fill, press);
        const Rgb ink = enabled ? (primary || use_override ? play::Look::ink_on(fill) : l.ink) : l.muted;
        const int size = b.h >= 60 ? 24 : 20;
        kit::text(c, font(), b.x + b.w / 2, font().centred(size, b.y + b.h / 2 + int(2 * press)), label, size, ink, 0);
    }

    // A round button in the launcher's glossy manner: a rim, a body lighter at the top, a highlight along the top
    // edge, its shadow; `press` 0..1 sinks it.
    void round_button(Canvas& c, double cx, double cy, double r, Rgb fill, double press) const {
        const auto& l = look();
        dot(c, cx, cy + 6, r, l.shadow(), l.dark ? 90 : 34);
        cy += 3 * press;
        const double k = c.scale(), pcx = cx * k, pcy = cy * k, pr = r * k;
        const Rgb rim = play::mix(fill, Rgb{0, 0, 0}, 40);
        const Rgb top = play::mix(fill, Rgb{255, 255, 255}, 46), bottom = play::mix(fill, Rgb{0, 0, 0}, 22);
        const int x0 = std::max(0, int(pcx - pr - 1)), x1 = std::min(c.pixel_w() - 1, int(pcx + pr + 1));
        const int y0 = std::max(0, int(pcy - pr - 1)), y1 = std::min(c.pixel_h() - 1, int(pcy + pr + 1));
        for (int y = y0; y <= y1; y++) {
            const double t = std::clamp((y + .5 - (pcy - pr)) / (2 * pr), 0.0, 1.0);
            const Rgb body = play::mix(top, bottom, int(t * 256));
            for (int x = x0; x <= x1; x++) {
                const double d = std::hypot(x + .5 - pcx, y + .5 - pcy);
                const double edge = pr - d;
                if (edge <= -.5) {
                    continue;
                }
                const Rgb col = edge < 1.2 * k ? rim : body;
                c.put_px(x, y, col, edge >= .5 ? 255 : int(255 * (edge + .5)));
            }
        }
        arc(c, cx, cy, r - 2, 1.6, .84, 1.16, Rgb{255, 255, 255}, l.dark ? 50 : 150);
    }

    void draw_face(Canvas& c, double cx, double cy, double r, const std::tm& tm) const;
    void draw_map(Canvas& c, const Box& m, std::time_t t) const;
    void build_map(const Canvas& like, const Box& m) const;
    void draw_dial(Canvas& c, const Dial& d, bool enabled, int value, const std::string& unit,
                   const std::string& locked_text = "", const std::string& shown = "") const;
    void top_clock(Canvas& c);
    void top_world(Canvas& c);
    void top_timer(Canvas& c);
    void top_stopwatch(Canvas& c);
    void top_alarms(Canvas& c);
    void top_ring(Canvas& c);
    void top_night(Canvas& c);
    void bottom_night(Canvas& c);
    void bottom_clock(Canvas& c);
    void bottom_world(Canvas& c);
    void bottom_timer(Canvas& c);
    void bottom_stopwatch(Canvas& c);
    void bottom_alarms(Canvas& c);
    void bottom_editor(Canvas& c);
    void bottom_ring(Canvas& c);

    void hints(Canvas& c, const std::vector<kit::Hint>& h) const {
        kit::key_hints(c, look(), font(), 320, 464, h, 0, 16);
    }
};

// =================================================================================================================
// Top panel.

void ClockApp::draw_top(Canvas& c) {
    c.fill(look().background);
    if (ringing_ != RingNone) {
        return top_ring(c);
    }
    if (night_) {
        return top_night(c);
    }
    switch (page_) {
    case ClockPage:
        top_clock(c);
        break;
    case WorldPage:
        top_world(c);
        break;
    case TimerPage:
        top_timer(c);
        break;
    case StopwatchPage:
        top_stopwatch(c);
        break;
    case AlarmsPage:
        top_alarms(c);
        break;
    default:
        break;
    }
}

void ClockApp::draw_face(Canvas& c, double cx, double cy, double r, const std::tm& tm) const {
    const auto& l = look();
    // The case: a soft shadow, a rim, the dial.
    dot(c, cx, cy + 6, r + 2, l.shadow(), l.dark ? 90 : 34);
    dot(c, cx, cy, r + 3, play::mix(l.line, l.panel, l.dark ? 60 : 30));
    const Rgb dial = l.dark ? play::mix(l.panel, l.background, 40) : play::mix(l.panel, Rgb{255, 255, 255}, 140);
    dot(c, cx, cy, r - 3, dial);
    arc(c, cx, cy, r - 3, 1.5, 0, 1, play::mix(dial, l.shadow(), l.dark ? 60 : 30));
    // Minute marks and hour batons.
    for (int i = 0; i < 60; i++) {
        const double turn = i / 60.0;
        const bool hour = i % 5 == 0;
        const double r0 = hour ? r * .80 : r * .885, r1 = r * .925;
        kit::line(c, ax(cx, r0, turn), ay(cy, r0, turn), ax(cx, r1, turn), ay(cy, r1, turn), hour ? 4.2 : 1.6,
                  hour ? l.ink : l.muted, hour ? 255 : 170);
    }
    // 12, 6 and 9 as numerals; at 3 a date window, the way a watch keeps it.
    const int ns = 28;
    kit::text(c, font(), int(cx), font().centred(ns, int(cy - r * .64)), "12", ns, l.ink, 0);
    kit::text(c, font(), int(cx), font().centred(ns, int(cy + r * .64)), "6", ns, l.ink, 0);
    kit::text(c, font(), int(cx - r * .64), font().centred(ns, int(cy)), "9", ns, l.ink, 0);
    {
        const int w = 46, h = 30, x = int(cx + r * .64 - w / 2.0), y = int(cy - h / 2.0);
        c.rounded_rect(x - 1, y - 1, w + 2, h + 2, 7, play::mix(dial, l.shadow(), l.dark ? 90 : 50));
        c.rounded_rect(x, y, w, h, 6, l.dark ? l.background : Rgb{255, 255, 255});
        kit::text(c, font(), x + w / 2, font().centred(20, y + h / 2), std::to_string(tm.tm_mday), 20, l.ink, 0);
    }
    // The hands: hour and minute in the ink, the second hand in the accent with a counterweight.
    const double sec = tm.tm_sec, min = tm.tm_min + sec / 60.0, hour = (tm.tm_hour % 12) + min / 60.0;
    auto hand = [&](double turn, double back, double len, double w, Rgb col) {
        const double x0 = ax(cx, -back, turn), y0 = ay(cy, -back, turn);
        const double x1 = ax(cx, len, turn), y1 = ay(cy, len, turn);
        kit::line(c, x0 + 1.5, y0 + 3, x1 + 1.5, y1 + 3, w, l.shadow(), l.dark ? 80 : 40);
        kit::line(c, x0, y0, x1, y1, w, col);
    };
    hand(hour / 12, r * .1, r * .5, 9, l.ink);
    hand(min / 60, r * .1, r * .76, 6, l.ink);
    dot(c, cx, cy, 8, l.ink);
    const double st = sec / 60;
    hand(st, r * .2, r * .86, 2.4, l.accent);
    dot(c, ax(cx, -r * .2, st), ay(cy, -r * .2, st), 6, l.accent);
    dot(c, cx, cy, 6, l.accent);
    dot(c, cx, cy, 2.5, dial);
}

void ClockApp::top_clock(Canvas& c) {
    const auto& l = look();
    const std::time_t t = wall_s();
    const Local here = here_time(t);
    const std::string place = zone_index_.count(here_) ? tr(zones_[size_t(zone_index_.at(here_))].city) : "";
    header(c, place.empty() ? tr("Clock") : place, offset_text(here.offset));
    draw_face(c, 190, 256, 164, here.tm);

    // The time in figures, the day and the date beside the face.
    const double cx = 498, h = 76;
    const std::string time = clock_text(here.tm.tm_hour, here.tm.tm_min, l.twelve_hour);
    Numerals::draw(c, cx, 136, h, time, l.ink, 0);
    if (l.twelve_hour) {
        kit::text(c, font(), int(cx), font().centred(20, 244), am_pm(here.tm.tm_hour), 20, l.muted, 0);
    }
    const int y0 = l.twelve_hour ? 290 : 280;
    kit::text(c, font(), int(cx), y0, tr(weekday_names[here.tm.tm_wday]), 28, l.ink, 0);
    const std::string date = long_date(here.tm);
    kit::text(c, font(), int(cx), y0 + 34, date, 20, l.muted, 0);
    char week[16];
    std::strftime(week, sizeof(week), "%V", &here.tm);
    kit::text(c, font(), int(cx), y0 + 64, fill(tr("Week {0}"), std::to_string(std::atoi(week))), 16, l.muted, 0);
    hints(c, {{"Y", tr("Nightstand")}, {"L R", tr("Pages")}});
}

void ClockApp::build_map(const Canvas& like, const Box& m) const {
    const auto& l = look();
    map_base_.resize_like(like, m.w, m.h);
    const Rgb ocean =
        l.dark ? play::mix(l.background, Rgb{30, 70, 110}, 70) : play::mix(l.panel, Rgb{150, 196, 232}, 120);
    const Rgb land =
        l.dark ? play::mix(l.panel, Rgb{120, 150, 120}, 60) : play::mix(Rgb{255, 255, 255}, Rgb{206, 196, 168}, 150);
    const Rgb coast = l.dark ? play::mix(land, Rgb{255, 255, 255}, 30) : play::mix(land, Rgb{90, 80, 60}, 60);
    map_base_.fill(ocean);
    const int pw = map_base_.pixel_w(), ph = map_base_.pixel_h();
    auto px = [&](int16_t lon) {
        return (lon / 10.0 + 180) / 360.0 * pw;
    };
    auto py = [&](int16_t lat) {
        return (84 - lat / 10.0) / 142.0 * ph;
    };
    // The graticule: every 30 degrees, faint.
    for (int lon = -150; lon < 180; lon += 30) {
        map_base_.fill_rect(int(std::lround((lon + 180) / 360.0 * m.w)), 0, 1, m.h,
                            l.dark ? Rgb{255, 255, 255} : Rgb{40, 80, 120}, 16);
    }
    for (int lat = -30; lat <= 60; lat += 30) {
        map_base_.fill_rect(0, int(std::lround((84 - lat) / 142.0 * m.h)), m.w, 1,
                            l.dark ? Rgb{255, 255, 255} : Rgb{40, 80, 120}, lat == 0 ? 34 : 16);
    }

    // Land: every ring filled together (even-odd), four samples a pixel row, the ends of each span by coverage.
    struct Edge {
        double x0, y0, x1, y1;
    };

    std::vector<Edge> edges;
    for (int r = 0; r < clock_map::ring_count; r++) {
        const int a = clock_map::ring_start[r], b = clock_map::ring_start[r + 1];
        for (int i = a; i < b; i++) {
            const int j = i + 1 < b ? i + 1 : a;
            edges.push_back({px(clock_map::points[2 * i]), py(clock_map::points[2 * i + 1]),
                             px(clock_map::points[2 * j]), py(clock_map::points[2 * j + 1])});
        }
    }
    std::vector<float> cover(size_t(pw) + 2);
    std::vector<double> xs;
    for (int y = 0; y < ph; y++) {
        std::fill(cover.begin(), cover.end(), 0.f);
        for (int s = 0; s < 4; s++) {
            const double sy = y + (s + .5) / 4;
            xs.clear();
            for (const auto& e : edges) {
                if ((e.y0 <= sy) != (e.y1 <= sy)) {
                    xs.push_back(e.x0 + (sy - e.y0) * (e.x1 - e.x0) / (e.y1 - e.y0));
                }
            }
            std::sort(xs.begin(), xs.end());
            for (size_t k = 0; k + 1 < xs.size(); k += 2) {
                const double xa = std::clamp(xs[k], 0.0, double(pw)), xb = std::clamp(xs[k + 1], 0.0, double(pw));
                if (xb <= xa) {
                    continue;
                }
                const int ia = int(xa), ib = int(xb);
                if (ia == ib) {
                    cover[size_t(ia)] += float((xb - xa) / 4);
                    continue;
                }
                cover[size_t(ia)] += float((ia + 1 - xa) / 4);
                for (int x = ia + 1; x < ib; x++) {
                    cover[size_t(x)] += .25f;
                }
                if (ib < pw) {
                    cover[size_t(ib)] += float((xb - ib) / 4);
                }
            }
        }
        for (int x = 0; x < pw; x++) {
            if (cover[size_t(x)] > 0) {
                map_base_.put_px(x, y, land, int(std::min(1.f, cover[size_t(x)]) * 255));
            }
        }
    }
    // The coast, thin.
    const double k = map_base_.scale();
    for (const auto& e : edges) {
        if (std::abs(e.x1 - e.x0) < pw / 2.0) {
            kit::line(map_base_, e.x0 / k, e.y0 / k, e.x1 / k, e.y1 / k, 1.0, coast, 150);
        }
    }
    map_dark_ = l.dark;
    map_accent_ = l.accent;
    map_scale_ = like.scale();
    map_minute_ = -1;
}

void ClockApp::draw_map(Canvas& c, const Box& m, std::time_t t) const {
    const auto& l = look();
    if (map_scale_ != c.scale() || map_dark_ != l.dark || map_base_.w() != m.w) {
        build_map(c, m);
    }
    const long minute = long(t / 60);
    if (minute != map_minute_) {
        // Night: the sun's height at every pixel, shaded through twilight (sun from 1 degree above the horizon to
        // 12 below), recomputed once a minute.
        map_lit_ = map_base_;
        const Sun sun = sun_at(double(minute) * 60);
        const int pw = map_lit_.pixel_w(), ph = map_lit_.pixel_h();
        constexpr double rad = pi / 180;
        std::vector<double> cos_h(static_cast<size_t>(pw));
        for (int x = 0; x < pw; x++) {
            cos_h[size_t(x)] = std::cos(((x + .5) / pw * 360 - 180 - sun.lon) * rad);
        }
        const double sd = std::sin(sun.lat * rad), cd = std::cos(sun.lat * rad);
        const double day = std::sin(1 * rad), dusk = std::sin(-12 * rad);
        const Rgb night = l.dark ? Rgb{0, 3, 12} : Rgb{14, 28, 60};
        const int depth = l.dark ? 150 : 120;
        for (int y = 0; y < ph; y++) {
            const double lat = (84 - (y + .5) / ph * 142) * rad;
            const double a = std::sin(lat) * sd, b = std::cos(lat) * cd;
            for (int x = 0; x < pw; x++) {
                const double hgt = a + b * cos_h[size_t(x)];
                if (hgt >= day) {
                    continue;
                }
                double f = std::clamp((day - hgt) / (day - dusk), 0.0, 1.0);
                f = f * f * (3 - 2 * f);
                map_lit_.put_px(x, y, night, int(f * depth));
            }
        }
        // The sun where it stands overhead.
        const double sx = (sun.lon + 180) / 360 * m.w, sy = (84 - sun.lat) / 142 * m.h;
        dot(map_lit_, sx, sy, 13, sun_colour, 50);
        dot(map_lit_, sx, sy, 8, sun_colour, 110);
        dot(map_lit_, sx, sy, 5.5, sun_colour);
        map_minute_ = minute;
    }
    play::soft_round(c, m.x, m.y + 4, m.w, m.h, 12, l.shadow(), l.dark ? 80 : 26);
    c.paste(map_lit_, m.x, m.y);
    // Round the corners: the background over what lies outside a 12 radius.
    {
        const double k = c.scale(), rr = 12 * k;
        const int x0 = c.to_px(m.x), y0 = c.to_px(m.y), x1 = c.to_px(m.x + m.w), y1 = c.to_px(m.y + m.h);
        const int n = int(std::ceil(rr));
        for (int dy = 0; dy < n; dy++) {
            for (int dx = 0; dx < n; dx++) {
                const double ex = rr - (dx + .5), ey = rr - (dy + .5), d = std::sqrt(ex * ex + ey * ey) - rr;
                if (d <= -.5) {
                    continue;
                }
                const int a = d >= .5 ? 255 : int(255 * (d + .5));
                c.put_px(x0 + dx, y0 + dy, l.background, a);
                c.put_px(x1 - 1 - dx, y0 + dy, l.background, a);
                c.put_px(x0 + dx, y1 - 1 - dy, l.background, a);
                c.put_px(x1 - 1 - dx, y1 - 1 - dy, l.background, a);
            }
        }
    }
    // The cities: ours as a ring, the pinned ones as dots with their time, the chosen one ringed in the accent.
    std::vector<Box> taken;
    auto place = [&](const Zone& z, bool label, bool chosen, bool own) {
        if (!z.placed) {
            return;
        }
        const double x = m.x + (z.lon + 180) / 360 * m.w, y = m.y + (84 - z.lat) / 142 * m.h;
        if (y < m.y + 4 || y > m.y + m.h - 4) {
            return;
        }
        if (chosen) {
            dot(c, x, y, 11, l.accent, 70);
            arc(c, x, y, 11, 2.4, 0, 1, l.accent);
        }
        if (own) {
            // Here: a ring, so it reads apart from the pinned dots.
            dot(c, x, y, 7, Rgb{255, 255, 255});
            arc(c, x, y, 5.5, 2.6, 0, 1, l.dark ? Rgb{12, 17, 26} : l.ink);
        } else {
            dot(c, x, y, 6, Rgb{255, 255, 255});
            dot(c, x, y, 4.2, l.accent);
        }
        if (!label) {
            return;
        }
        Local lt = clocks_.at(z.name, t);
        const std::string text = tr(z.city) + "  " + clock_text(lt.tm.tm_hour, lt.tm.tm_min, l.twelve_hour);
        const int w = font().measure(text, 16) + 16, h = 24;
        const int ix = int(x), iy = int(y);
        const Box tries[] = {{ix + 10, iy - h / 2, w, h},     {ix - 10 - w, iy - h / 2, w, h},
                             {ix - w / 2, iy - 12 - h, w, h}, {ix - w / 2, iy + 12, w, h},
                             {ix + 6, iy - 8 - h, w, h},      {ix + 6, iy + 8, w, h},
                             {ix - 6 - w, iy - 8 - h, w, h},  {ix - 6 - w, iy + 8, w, h}};
        for (const Box& b : tries) {
            if (b.x < m.x + 4 || b.x + b.w > m.x + m.w - 4 || b.y < m.y + 4 || b.y + b.h > m.y + m.h - 4) {
                continue;
            }
            bool clash = false;
            for (const Box& o : taken) {
                if (b.x < o.x + o.w + 4 && o.x < b.x + b.w + 4 && b.y < o.y + o.h + 2 && o.y < b.y + b.h + 2) {
                    clash = true;
                }
            }
            if (clash) {
                continue;
            }
            taken.push_back(b);
            c.rounded_rect(b.x, b.y, b.w, b.h, 8, l.panel, 225);
            kit::text(c, font(), b.x + 8, font().centred(16, b.y + h / 2), text, 16, chosen ? l.ink : l.ink);
            return;
        }
    };
    const int shown = shown_zone();
    // Reserve the dots first so labels keep off them.
    for (const auto& name : pinned_) {
        if (zone_index_.count(name)) {
            const Zone& z = zones_[size_t(zone_index_.at(name))];
            if (z.placed) {
                const int x = int(m.x + (z.lon + 180) / 360 * m.w), y = int(m.y + (84 - z.lat) / 142 * m.h);
                taken.push_back({x - 6, y - 6, 12, 12});
            }
        }
    }
    if (zone_index_.count(here_)) {
        const Zone& z = zones_[size_t(zone_index_.at(here_))];
        if (z.placed) {
            const int x = int(m.x + (z.lon + 180) / 360 * m.w), y = int(m.y + (84 - z.lat) / 142 * m.h);
            taken.push_back({x - 7, y - 7, 14, 14});
        }
        place(z, false, false, true);
    }
    if (shown >= 0 && !pinned(zones_[size_t(shown)].name)) {
        place(zones_[size_t(shown)], true, true, false);
    }
    for (const auto& name : pinned_) {
        if (zone_index_.count(name)) {
            const int zi = zone_index_.at(name);
            place(zones_[size_t(zi)], true, zi == shown, false);
        }
    }
}

void ClockApp::top_world(Canvas& c) {
    const auto& l = look();
    const std::time_t t = wall_s();
    const Sun sun = sun_at(double(t));
    const std::string where = tr("Sun overhead") + " " + std::to_string(int(std::lround(std::abs(sun.lat)))) + "°" +
                              tr(sun.lat >= 0 ? "N" : "S") + " " + std::to_string(int(std::lround(std::abs(sun.lon)))) +
                              "°" + tr(sun.lon >= 0 ? "E" : "W");
    header(c, tr("World clock"), where);
    const Box m{24, 48, 592, 234};
    draw_map(c, m, t);

    // The chosen city, large.
    const Box card{24, 298, 592, 140};
    play::card(c, l, card);
    const int zi = shown_zone();
    if (zi < 0) {
        kit::text(c, font(), 320, font().centred(20, card.y + card.h / 2), tr("Pin a city from the list below"), 20,
                  l.muted, 0);
    } else {
        const Zone& z = zones_[size_t(zi)];
        Local lt = clocks_.at(z.name, t);
        const Local here = here_time(t);
        const double height = z.placed ? sun_height(sun, z.lat, z.lon) : 1;
        const bool day = height > std::sin(-0.833 * pi / 180);
        const bool twilight = !day && height > std::sin(-6 * pi / 180);
        play::icon_badge(c, l, card.x + 18, card.y + 20, day ? Icon::Sun : Icon::Moon, day);
        kit::text(c, font(), card.x + 76, card.y + 44, font().fit(tr(z.city), 28, 270), 28, l.ink);
        kit::text(c, font(), card.x + 76, card.y + 70, font().fit(tr(z.country), 20, 270), 20, l.muted);
        // How it relates to here: the day and the difference.
        const long diff = lt.offset - here.offset;
        std::string rel = relation_words(diff);
        const int dd = (lt.tm.tm_year - here.tm.tm_year) * 400 + (lt.tm.tm_yday - here.tm.tm_yday);
        if (dd > 0) {
            rel = tr("Tomorrow") + ", " + rel;
        }
        if (dd < 0) {
            rel = tr("Yesterday") + ", " + rel;
        }
        const std::string state = day ? tr("Daylight") : twilight ? tr("Twilight") : tr("Night");
        kit::text(c, font(), card.x + 76, card.y + 100, state + "  ·  " + offset_text(lt.offset), 16, l.muted);
        kit::text(c, font(), card.x + 76, card.y + 124, rel, 16, l.muted);
        const std::string time = clock_text(lt.tm.tm_hour, lt.tm.tm_min, l.twelve_hour);
        Numerals::draw(c, card.x + card.w - 24, card.y + 28, 64, time, l.ink, 1);
        if (l.twelve_hour) {
            kit::text(c, font(), card.x + card.w - 24, card.y + 122, am_pm(lt.tm.tm_hour), 16, l.muted, 1);
        }
    }
    hints(c, {{"UP DOWN", tr("Cities")}, {"LEFT RIGHT", tr("Region")}, {"A", tr("Pin")}, {"L R", tr("Pages")}});
}

void ClockApp::top_timer(Canvas& c) {
    const auto& l = look();
    // The honest part, while it matters: it does not ring from Home or asleep.
    header(c, tr("Timer"), timer_state_ == TimerRunning ? tr("Rings only while Clock is open") : "");
    const double cx = 320, cy = 250, r = 196;
    const long left = timer_left_ms();
    const long total = timer_state_ == TimerIdle ? std::max(1L, timer_set_ms()) : std::max(1L, timer_total_);
    // Whole seconds, as the figures show: the ring and the number agree.
    double frac = timer_state_ == TimerIdle ? (timer_set_ms() > 0 ? 1 : 0) : double((left + 999) / 1000 * 1000) / total;
    frac = std::clamp(frac, 0.0, 1.0);
    arc(c, cx, cy, r, 14, 0, 1, play::mix(l.background, l.line, 200));
    const Rgb ring = timer_state_ == TimerPaused ? l.muted
                     : timer_state_ == TimerIdle ? play::mix(l.accent, l.background, 120)
                                                 : l.accent;
    if (frac > 0) {
        arc(c, cx, cy, r, 14, 0, frac, ring, 255, true);
    }
    if (frac > 0 && frac < 1) {
        dot(c, ax(cx, r - 7, frac), ay(cy, r - 7, frac), 11, ring);
    }
    if (!timer_flying_) {
        const std::string text = timer_text(left);
        const double h = text.size() > 5 ? 84 : 104;
        Numerals::draw(c, cx, cy - h / 2 - 8, h, text, timer_state_ == TimerIdle ? l.muted : l.ink, 0);
    }
    std::string below;
    switch (timer_state_) {
    case TimerRunning: {
        const Local end = here_time(std::time_t(timer_end_wall() / 1000));
        below = tr("Ends at") + " " + clock_text(end.tm.tm_hour, end.tm.tm_min, l.twelve_hour) +
                (l.twelve_hour ? std::string(" ") + am_pm(end.tm.tm_hour) : "");
        break;
    }
    case TimerPaused:
        below = tr("Paused");
        break;
    case TimerDone:
        below = tr("Time's up");
        break;
    default:
        below = !ended_.empty() ? ended_ : timer_set_ms() ? tr("Ready") : tr("Turn the dial below");
        break;
    }
    kit::text(c, font(), int(cx), int(cy + 90), below, 24, l.muted, 0);
    const char* go = timer_state_ == TimerRunning ? "Pause" : timer_state_ == TimerPaused ? "Resume" : "Start";
    hints(c, {{"UP DOWN", tr("Turn")}, {"LEFT RIGHT", tr("Min/Sec")}, {"A", tr(go)}, {"X", tr("Reset")}});
}

void ClockApp::top_stopwatch(Canvas& c) {
    const auto& l = look();
    header(c, tr("Stopwatch"));
    const long e = sw_elapsed();
    Numerals::draw(c, 320, 58, 96, stopwatch_text(e), sw_running_ || e ? l.ink : l.muted, 0);
    const long lap_now = e - (laps_.empty() ? 0 : laps_.back());
    if (sw_running_ || !laps_.empty()) {
        kit::text(c, font(), 320, 190,
                  tr("Lap") + " " + std::to_string(laps_.size() + 1) + "   " + stopwatch_text(lap_now), 20, l.muted, 0);
    }

    // The laps, newest first.
    const Box p = laps_box();
    play::card(c, l, p);
    const int n = int(laps_.size()) - hidden_laps_;
    kit::text(c, font(), p.x + 22, p.y + 24, tr("Lap"), 16, l.muted);
    kit::text(c, font(), p.x + 360, p.y + 24, tr("Lap time"), 16, l.muted, 1);
    kit::text(c, font(), p.x + p.w - 22, p.y + 24, tr("Total"), 16, l.muted, 1);
    c.fill_rect(p.x + 12, p.y + 32, p.w - 24, 1, l.line);
    const Box rows{p.x + 6, p.y + 34, p.w - 12, p.h - 40};
    laps_canvas_.resize_like(c, rows.w, rows.h);
    laps_canvas_.fill(l.panel);
    if (n <= 0) {
        kit::text(laps_canvas_, font(), rows.w / 2, rows.h / 2 + 6, tr("Laps land here"), 20, l.muted, 0);
    } else {
        long fastest = -1, slowest = -1;
        int fi = -1, si = -1;
        for (int i = 0; i < n; i++) {
            const long d = laps_[size_t(i)] - (i ? laps_[size_t(i - 1)] : 0);
            if (fi < 0 || d < fastest) {
                fastest = d, fi = i;
            }
            if (si < 0 || d > slowest) {
                slowest = d, si = i;
            }
        }
        const double feed = lap_arrive_ * lap_h;
        const int skip = std::clamp(laps_scroll_, 0, std::max(0, n - laps_visible));
        for (int k = 0; k + skip < n; k++) {
            const int i = n - 1 - k - skip;
            const int y = int(std::lround(k * lap_h - lap_h + feed + lap_h));
            const int top = y - int(std::lround(lap_arrive_ * lap_h));
            if (top > rows.h) {
                break;
            }
            const long d = laps_[size_t(i)] - (i ? laps_[size_t(i - 1)] : 0);
            const int base = top + lap_h / 2 + 8;
            Rgb ink = l.ink;
            std::string tag;
            if (n >= 3 && i == fi) {
                ink = good, tag = tr("Fastest");
            }
            if (n >= 3 && i == si) {
                ink = bad, tag = tr("Slowest");
            }
            kit::text(laps_canvas_, font(), 16, base, tr("Lap") + " " + std::to_string(i + 1), 20, l.muted);
            if (!tag.empty()) {
                const int tw = font().measure(tag, 16) + 16;
                laps_canvas_.rounded_rect(120, top + lap_h / 2 - 12, tw, 24, 12, ink, 40);
                kit::text(laps_canvas_, font(), 128, font().centred(16, top + lap_h / 2), tag, 16, ink);
            }
            kit::text(laps_canvas_, font(), 354, base, stopwatch_text(d), 24, ink, 1);
            kit::text(laps_canvas_, font(), rows.w - 16, base, stopwatch_text(laps_[size_t(i)]), 20, l.muted, 1);
            if (k) {
                laps_canvas_.fill_rect(10, top, rows.w - 20, 1, l.line, 120);
            }
        }
        // The bottom of the list fades into the card; older laps below say how many.
        for (int k = 0; k < 16; k++) {
            laps_canvas_.fill_rect(0, rows.h - 16 + k, rows.w, 1, l.panel, k * 16);
        }
        const int below = n - skip - laps_visible;
        if (below > 0) {
            const std::string more = fill(tr("{0} more"), std::to_string(below));
            const int w = font().measure(more, 16) + 20;
            play::chip(laps_canvas_, l, font(), rows.w - 12 - w, rows.h - 16, more, false);
        }
    }
    c.paste(laps_canvas_, rows.x, rows.y);
    std::vector<kit::Hint> keys = {
        {"A", tr(sw_running_ ? "Stop" : "Start")}, {"Y", tr("Lap")}, {"X", tr("Reset")}, {"L R", tr("Pages")}};
    if (n > laps_visible) {
        keys.insert(keys.begin() + 3, {"UP DOWN", tr("Laps")});
    }
    hints(c, keys);
}

void ClockApp::top_alarms(Canvas& c) {
    const auto& l = look();
    header(c, tr("Alarms"), missed_.empty() ? "" : fill(tr("Missed alarm {0}"), missed_));
    const long now_s = long(wall_s());
    if (editing()) {
        // The alarm being set, as it will ring.
        kit::text(c, font(), 320, 84, tr(edit_ < 0 ? "New alarm" : "Edit alarm"), 20, l.muted, 0);
        if (!alarm_flying_) {
            Numerals::draw(c, 320, 104, 116, clock_text(draft_.hour, draft_.minute, l.twelve_hour), l.ink, 0);
            if (l.twelve_hour) {
                kit::text(c, font(), 320, 260, am_pm(draft_.hour), 20, l.muted, 0);
            }
        }
        Alarm a = draft_;
        a.on = true, a.snooze = 0, a.rung = 0; // as Save keeps it
        const long when = next_ring(a, std::time_t(now_s));
        std::string s = days_text(draft_.days);
        if (when) {
            s += "  ·  " + day_word(when) + ", " + until_text(when - now_s);
        }
        kit::text(c, font(), 320, 296, s, 20, l.muted, 0);
    } else {
        long when = 0;
        const int next = next_alarm(when);
        kit::text(c, font(), 320, 84, tr("Next alarm"), 20, l.muted, 0);
        if (next < 0) {
            Numerals::draw(c, 320, 104, 116, "--:--", play::mix(l.muted, l.background, 110), 0);
            kit::text(c, font(), 320, 262, tr(alarms_.empty() ? "No alarms yet" : "All alarms are off"), 24, l.muted,
                      0);
        } else if (!alarm_flying_) {
            const Local lt = here_time(std::time_t(when));
            Numerals::draw(c, 320, 104, 116, clock_text(lt.tm.tm_hour, lt.tm.tm_min, l.twelve_hour), l.ink, 0);
            std::string s = day_word(when) + ", " + until_text(when - now_s);
            if (l.twelve_hour) {
                s = std::string(am_pm(lt.tm.tm_hour)) + "  ·  " + s;
            }
            if (alarms_[size_t(next)].snooze) {
                s = tr("Snoozed") + "  ·  " + s;
            }
            kit::text(c, font(), 320, 262, s, 24, l.muted, 0);
        }
    }
    // The honest part: no wake from sleep yet.
    const Box note{24, 336, 592, 92};
    play::card(c, l, note);
    play::icon_badge(c, l, note.x + 16, note.y + 24, Icon::Info);
    // The second sentence breaks onto two lines at a space when the language needs the room.
    const int text_w = note.w - 74 - 16;
    const std::string body = tr("Leave it on screen: the handheld cannot wake from sleep yet.");
    std::string first = body, rest;
    if (font().measure(body, 16) > text_w) {
        size_t cut = body.size();
        while (cut > 0 && (body[cut] != ' ' || font().measure(body.substr(0, cut), 16) > text_w)) {
            cut--;
        }
        if (cut > 0) {
            first = body.substr(0, cut), rest = body.substr(cut + 1);
        }
    }
    const int top = rest.empty() ? 0 : -8;
    kit::text(c, font(), note.x + 74, note.y + 38 + top,
              font().fit(tr("Alarms ring only while Clock is open."), 20, text_w), 20, l.ink);
    kit::text(c, font(), note.x + 74, note.y + 66 + top, font().fit(first, 16, text_w), 16, l.muted);
    if (!rest.empty()) {
        kit::text(c, font(), note.x + 74, note.y + 84 + top, font().fit(rest, 16, text_w), 16, l.muted);
    }
    if (editing()) {
        hints(c, {{"LEFT RIGHT", ""},
                  {"UP DOWN", tr(edit_day_ >= 0 ? "On/off" : "Turn")},
                  {"Y", tr("Repeat")},
                  {"A", tr("Save")},
                  {"B", tr("Cancel")}});
    } else {
        std::vector<kit::Hint> keys = {{"A", tr("Edit")}, {"X", tr("New")}, {"Y", tr("On/off")}, {"L R", tr("Pages")}};
        if (can_undo(UndoAlarm)) {
            keys[3] = {"SELECT", tr("Undo")};
        }
        hints(c, keys);
    }
}

void ClockApp::top_ring(Canvas& c) {
    const auto& l = look();
    const double cx = 320, cy = 238, r = 150;
    // Rings spreading out from the face, one every second or so.
    if (animations()) {
        for (int k = 0; k < 3; k++) {
            const double ph = std::fmod(pulse_ * .6 + k / 3.0, 1.0);
            arc(c, cx, cy, r + 4 + ph * 86, 3, 0, 1, l.accent, int(140 * (1 - ph) * (1 - ph)));
        }
    }
    dot(c, cx, cy, r, play::mix(l.background, l.accent, l.dark ? 50 : 36));
    arc(c, cx, cy, r, 4, 0, 1, l.accent);
    const bool alarm = ringing_ == RingAlarm;
    kit::text(c, font(), int(cx), int(cy - 78), tr(alarm ? "Alarm" : "Timer"), 24, l.ink, 0);
    std::string text = "00:00";
    if (alarm) {
        const Local here = here_time(wall_s());
        text = clock_text(here.tm.tm_hour, here.tm.tm_min, l.twelve_hour);
    }
    Numerals::draw(c, cx, cy - 40, 80, text, l.ink, 0);
    std::string below = tr("Time's up");
    if (alarm && ring_alarm_ >= 0 && ring_alarm_ < int(alarms_.size())) {
        below = days_text(alarms_[size_t(ring_alarm_)].days);
    }
    kit::text(c, font(), int(cx), int(cy + 82), below, 20, l.muted, 0);
    if (alarm) {
        hints(c, {{"A", tr("Stop")}, {"X", tr("Snooze")}});
    } else {
        hints(c, {{"A", tr("Stop")}, {"X", tr("+1 minute")}});
    }
}

void ClockApp::top_night(Canvas& c) {
    // Dim by what is drawn: black, and figures in a low warm grey (brighter for a few seconds after a tap).
    const bool lit = night_lit();
    const Rgb ink = lit ? Rgb{214, 214, 222} : Rgb{96, 66, 52}, muted = lit ? Rgb{140, 140, 152} : Rgb{58, 42, 34};
    c.fill(Rgb{0, 0, 0});
    const std::time_t t = wall_s();
    const Local here = here_time(t);
    const bool twelve = look().twelve_hour;
    Numerals::draw(c, 320, 110, 170, clock_text(here.tm.tm_hour, here.tm.tm_min, twelve), ink, 0);
    std::string day = tr(weekday_names[here.tm.tm_wday]) + "  ·  " + long_date(here.tm);
    if (twelve) {
        day = am_pm(here.tm.tm_hour) + "  ·  " + day;
    }
    kit::text(c, font(), 320, 334, day, 24, muted, 0);
    long when = 0;
    if (next_alarm(when) >= 0) {
        const Local a = here_time(std::time_t(when));
        std::string s = clock_text(a.tm.tm_hour, a.tm.tm_min, twelve);
        if (twelve) {
            s += " " + am_pm(a.tm.tm_hour);
        }
        s = tr("Next alarm") + "  " + s + "  ·  " + day_word(when);
        const int w = font().measure(s, 20) + 36;
        play::icon(c, look(), Icon::Clock, 320 - w / 2 + 12, 392, 20, muted);
        kit::text(c, font(), 320 - w / 2 + 32, font().centred(20, 392), s, 20, muted);
    } else {
        kit::text(c, font(), 320, 400, tr("No alarm set"), 20, muted, 0);
    }
    if (!missed_.empty()) {
        kit::text(c, font(), 320, 440, fill(tr("Missed alarm {0}"), missed_), 20, ink, 0);
    }
}

void ClockApp::bottom_night(Canvas& c) {
    c.fill(Rgb{0, 0, 0});
    if (!night_lit()) {
        kit::text(c, font(), 320, font().centred(16, 240), tr("Tap to light up"), 16, Rgb{34, 26, 22}, 0);
        return;
    }
    const auto& l = look();
    kit::text(c, font(), 320, 200, tr("Nightstand"), 28, Rgb{214, 214, 222}, 0);
    kit::text(c, font(), 320, 240, tr("Alarms ring only while Clock is open."), 16, Rgb{140, 140, 152}, 0);
    play::raised(c, l, night_leave_box().x, night_leave_box().y, night_leave_box().w, night_leave_box().h, 18,
                 Rgb{44, 46, 54}, 0);
    kit::text(c, font(), 320, font().centred(24, night_leave_box().y + night_leave_box().h / 2), tr("Leave"), 24,
              Rgb{230, 230, 236}, 0);
    kit::key_hints(c, l, font(), 320, 464, {{"B", tr("Leave")}}, 0, 16);
}

// =================================================================================================================
// Bottom panel.

void ClockApp::draw_bottom(Canvas& c) {
    play::backdrop(c, look());
    if (ringing_ != RingNone) {
        return bottom_ring(c);
    }
    if (night_) {
        return bottom_night(c);
    }
    if (editing() && page_ == AlarmsPage) {
        return bottom_editor(c);
    }
    tabs(c);
    switch (page_) {
    case ClockPage:
        bottom_clock(c);
        break;
    case WorldPage:
        bottom_world(c);
        break;
    case TimerPage:
        bottom_timer(c);
        break;
    case StopwatchPage:
        bottom_stopwatch(c);
        break;
    case AlarmsPage:
        bottom_alarms(c);
        break;
    default:
        break;
    }
}

void ClockApp::bottom_clock(Canvas& c) {
    const auto& l = look();
    const std::time_t t = wall_s();
    const Local here = here_time(t);
    const Sun sun = sun_at(double(t));
    kit::text(c, font(), 28, 80, tr("Your cities"), 16, l.muted);
    for (int i = 0; i < 4; i++) {
        const Box b = city_card(i);
        if (i >= city_cards()) {
            // More pinned than fit: the rest are on the World page.
            play::card(c, l, b);
            const std::string more = fill(tr("{0} more"), std::to_string(int(pinned_.size()) - city_cards()));
            kit::text(c, font(), b.x + b.w / 2, font().centred(24, b.y + b.h / 2 - 12), "+ " + more, 24, l.ink, 0);
            kit::text(c, font(), b.x + b.w / 2, font().centred(16, b.y + b.h / 2 + 20), tr("World clock"), 16, l.muted,
                      0);
            continue;
        }
        if (i >= int(pinned_.size()) || !zone_index_.count(pinned_[size_t(i)])) {
            // An empty place that says how to fill it.
            c.rounded_rect(b.x, b.y, b.w, b.h, 14, l.line, 120);
            c.rounded_rect(b.x + 2, b.y + 2, b.w - 4, b.h - 4, 12, play::mix(l.background, l.panel, 128), 200);
            kit::text(c, font(), b.x + b.w / 2, font().centred(20, b.y + b.h / 2), "+  " + tr("Pin a city"), 20,
                      l.muted, 0);
            continue;
        }
        const Zone& z = zones_[size_t(zone_index_.at(pinned_[size_t(i)]))];
        const Local lt = clocks_.at(z.name, t);
        play::card(c, l, b);
        const bool day = !z.placed || sun_height(sun, z.lat, z.lon) > std::sin(-0.833 * pi / 180);
        kit::text(c, font(), b.x + 18, b.y + 32, font().fit(tr(z.city), 20, b.w - 70), 20, l.ink);
        play::icon(c, l, day ? Icon::Sun : Icon::Moon, b.x + b.w - 28, b.y + 26, 22, day ? sun_colour : l.muted);
        Numerals::draw(c, b.x + 18, b.y + 50, 38, clock_text(lt.tm.tm_hour, lt.tm.tm_min, l.twelve_hour), l.ink);
        std::string rel = tr(difference_text(lt.offset - here.offset));
        const int dd = (lt.tm.tm_year - here.tm.tm_year) * 400 + (lt.tm.tm_yday - here.tm.tm_yday);
        if (dd) {
            kit::text(c, font(), b.x + b.w - 18, b.y + 66, tr(dd > 0 ? "Tomorrow" : "Yesterday"), 16, l.muted, 1);
        }
        if (l.twelve_hour) {
            rel = std::string(am_pm(lt.tm.tm_hour)) + "  " + rel;
        }
        kit::text(c, font(), b.x + b.w - 18, b.y + 88, rel, 16, l.muted, 1);
    }
    // The next alarm.
    const Box a = alarm_card();
    play::card(c, l, a);
    long when = 0;
    const int next = next_alarm(when);
    play::icon_badge(c, l, a.x + 18, a.y + (a.h - 44) / 2, Icon::Clock, next >= 0);
    if (next < 0) {
        kit::text(c, font(), a.x + 78, a.y + 38, tr("No alarm set"), 24, l.ink);
        kit::text(c, font(), a.x + 78, a.y + 64, tr("Set one on the Alarms page"), 16, l.muted);
    } else {
        const Local lt = here_time(std::time_t(when));
        kit::text(c, font(), a.x + 78, a.y + 32,
                  font().fit(tr("Next alarm") + "  ·  " + until_text(when - long(t)), 16, a.w - 96), 16, l.muted);
        std::string s = clock_text(lt.tm.tm_hour, lt.tm.tm_min, l.twelve_hour);
        if (l.twelve_hour) {
            s += std::string(" ") + am_pm(lt.tm.tm_hour);
        }
        kit::text(c, font(), a.x + 78, a.y + 66, font().fit(s + "  ·  " + day_word(when), 24, a.w - 96), 24, l.ink);
    }
    // The nightstand: the face to sleep beside.
    {
        const Box n = night_button();
        play::card(c, l, n);
        play::icon(c, l, Icon::Moon, n.x + n.w / 2, n.y + 30, 28, l.accent);
        kit::text(c, font(), n.x + n.w / 2, n.y + 70, font().fit(tr("Nightstand"), 16, n.w - 12), 16, l.ink, 0);
    }
    // What else is running.
    std::vector<std::string> running;
    if (timer_state_ == TimerRunning) {
        const Local end = here_time(std::time_t(timer_end_wall() / 1000));
        running.push_back(tr("Timer ends at") + " " + clock_text(end.tm.tm_hour, end.tm.tm_min, l.twelve_hour));
    } else if (timer_state_ == TimerPaused) {
        running.push_back(tr("Timer paused"));
    }
    if (sw_running_) {
        running.push_back(tr("Stopwatch running"));
    }
    if (!ended_.empty()) {
        running.push_back(ended_);
    }
    if (!missed_.empty()) {
        running.push_back(fill(tr("Missed alarm {0}"), missed_));
    }
    int w = 0;
    for (const auto& s : running) {
        w += font().measure(s, 16) + 24 + 10;
    }
    int x = 320 - (w - 10) / 2;
    for (const auto& s : running) {
        x += play::chip(c, l, font(), x, 446, s, true) + 10;
    }
}

void ClockApp::bottom_world(Canvas& c) {
    const auto& l = look();
    // Regions.
    const Box rt = region_track();
    play::sunken(c, l, rt, rt.h / 2);
    const double w = double(rt.w) / region_count;
    play::raised(c, l, rt.x + 3 + int(std::lround(region_shown_ * w)), rt.y + 3, int(w) - 6, rt.h - 6, (rt.h - 6) / 2,
                 play::mix(l.panel, l.accent, 70), 0, false);
    for (int i = 0; i < region_count; i++) {
        const Box b = region_box(i);
        const double lit = 1 - std::min(1.0, std::abs(region_shown_ - i));
        const Rgb ink = play::mix(l.muted, l.ink, int(lit * 256));
        kit::text(c, font(), b.x + b.w / 2, font().centred(16, b.y + b.h / 2),
                  font().fit(tr(region_names[i]), 16, b.w - 6), 16, ink, 0);
    }
    // The list, clipped to its box.
    const Box lb = list_box();
    list_canvas_.resize_like(c, lb.w, lb.h);
    list_canvas_.fill(l.panel);
    const std::time_t t = wall_s();
    const Local here = here_time(t);
    if (rows_.empty()) {
        kit::text(list_canvas_, font(), lb.w / 2, lb.h / 2 - 10, tr("No cities pinned yet"), 24, l.ink, 0);
        kit::text(list_canvas_, font(), lb.w / 2, lb.h / 2 + 22, tr("Pick a region and tap + beside a city"), 16,
                  l.muted, 0);
    }
    if (region_ == 0 && !rows_.empty() && int(rows_.size()) * row_h + 60 < lb.h) {
        const int y = int(rows_.size()) * row_h + 40;
        kit::text(list_canvas_, font(), lb.w / 2, y,
                  tr(int(rows_.size()) < max_cities ? "Pick a region to pin more cities, up to eight"
                                                    : "Eight cities pinned: tap a check to remove one"),
                  16, l.muted, 0);
    }
    const int first = std::max(0, int(scroll_ / row_h));
    for (int i = first; i < int(rows_.size()); i++) {
        const int top = int(std::lround(i * double(row_h) - scroll_));
        if (top >= lb.h) {
            break;
        }
        const Zone& z = zones_[size_t(rows_[size_t(i)])];
        if (i == focus_) {
            list_canvas_.rounded_rect(4, top + 3, lb.w - 8, row_h - 6, 10, l.focus);
            if (show_focus_) {
                list_canvas_.rounded_rect(4, top + 3, 5, row_h - 6, 2, l.accent);
            }
        }
        kit::text(list_canvas_, font(), 18, top + 25, font().fit(tr(z.city), 20, 300), 20, l.ink);
        kit::text(list_canvas_, font(), 18, top + 46, font().fit(tr(z.country), 16, 300), 16, l.muted);
        const Local lt = clocks_.at(z.name, t);
        std::string time = clock_text(lt.tm.tm_hour, lt.tm.tm_min, l.twelve_hour);
        if (l.twelve_hour) {
            time += std::string(" ") + am_pm(lt.tm.tm_hour);
        }
        kit::text(list_canvas_, font(), lb.w - 82, top + 26, time, 24, l.ink, 1);
        const int dd = (lt.tm.tm_year - here.tm.tm_year) * 400 + (lt.tm.tm_yday - here.tm.tm_yday);
        std::string sub = offset_text(lt.offset);
        if (dd) {
            sub = tr(dd > 0 ? "Tomorrow" : "Yesterday") + "  ·  " + sub;
        }
        kit::text(list_canvas_, font(), lb.w - 82, top + 46, sub, 16, l.muted, 1);
        // The pin: filled with a check when pinned, an outlined + when not.
        const double px = lb.w - 36, py = top + row_h / 2.0;
        if (pinned(z.name)) {
            dot(list_canvas_, px, py, 17, l.accent);
            play::icon(list_canvas_, l, Icon::Check, int(px), int(py), 18, l.on_accent);
        } else {
            arc(list_canvas_, px, py, 17, 2, 0, 1, play::mix(l.line, l.muted, 120));
            kit::line(list_canvas_, px - 7, py, px + 7, py, 2.4, l.muted);
            kit::line(list_canvas_, px, py - 7, px, py + 7, 2.4, l.muted);
        }
        if (i + 1 < int(rows_.size()) && i + 1 != focus_ && i != focus_) {
            list_canvas_.fill_rect(16, top + row_h - 1, lb.w - 32, 1, l.line, 140);
        }
    }
    // Soft edges where the list scrolls under.
    if (scroll_ > 0) {
        for (int k = 0; k < 12; k++) {
            list_canvas_.fill_rect(0, k, lb.w, 1, l.panel, 255 - k * 20);
        }
    }
    if (scroll_ < max_scroll()) {
        for (int k = 0; k < 12; k++) {
            list_canvas_.fill_rect(0, lb.h - 1 - k, lb.w, 1, l.panel, 255 - k * 20);
        }
    }
    play::soft_round(c, lb.x, lb.y + 3, lb.w, lb.h, 14, l.shadow(), l.dark ? 70 : 22);
    c.rounded_rect(lb.x - 1, lb.y - 1, lb.w + 2, lb.h + 2, 15, l.line);
    c.paste(list_canvas_, lb.x, lb.y);
    // The list's corners, rounded at the top (the bottom runs off the panel).
    for (int corner = 0; corner < 2; corner++) {
        const int r = 14;
        for (int dy = 0; dy < r; dy++) {
            for (int dx = 0; dx < r; dx++) {
                const double ex = r - (dx + .5), ey = r - (dy + .5);
                const double d = std::sqrt(ex * ex + ey * ey) - r;
                if (d < -.5) {
                    continue;
                }
                const int x = corner ? lb.x + lb.w - 1 - dx : lb.x + dx;
                c.fill_rect(x, lb.y + dy, 1, 1, l.background, d > .5 ? 255 : int(255 * (d + .5)));
            }
        }
    }
    // A scroll bar when the list is longer than its box.
    if (max_scroll() > 0) {
        const double view = lb.h, total = rows_.size() * double(row_h);
        const int bh = std::max(28, int(view * view / total));
        const int by = lb.y + 4 + int((view - 8 - bh) * scroll_ / max_scroll());
        c.rounded_rect(lb.x + lb.w - 6, by, 3, bh, 1, l.muted, 160);
    }
}

void ClockApp::draw_dial(Canvas& c, const Dial& d, bool enabled, int value, const std::string& unit,
                         const std::string& locked_text, const std::string& shown) const {
    const auto& l = look();
    const double cx = d.cx, cy = d.cy, r = d.r;
    // The base: a recessed ring that carries the scale.
    dot(c, cx, cy + 3, r + 2, l.shadow(), l.dark ? 70 : 24);
    dot(c, cx, cy, r, play::mix(l.line, l.background, 60));
    dot(c, cx, cy, r - 2, play::mix(l.background, l.panel, l.dark ? 90 : 150));
    const int n = d.per_turn, major = n / 12;
    for (int i = 0; i < n; i++) {
        const double turn = double(i) / n;
        const bool big = i % major == 0;
        const double r0 = big ? r - 22 : r - 15, r1 = r - 8;
        kit::line(c, ax(cx, r0, turn), ay(cy, r0, turn), ax(cx, r1, turn), ay(cy, r1, turn), big ? 2.6 : 1.4,
                  big ? l.ink : l.muted, big ? 220 : 150);
    }
    // How far round the value is, in the accent.
    const double frac = double(((value % n) + n) % n) / n;
    if (frac > 0) {
        arc(c, cx, cy, r - 26, 4, 0, frac, enabled ? l.accent : l.muted, 255, true);
    }
    // The knob: raised, with ridges along its edge and a finger dimple that turn with it.
    const double rk = r - 40;
    dot(c, cx + 2, cy + 7, rk, l.shadow(), l.dark ? 110 : 46);
    const Rgb body = l.dark ? play::mix(l.panel, l.line, 90) : play::mix(l.panel, Rgb{255, 255, 255}, 120);
    play::glossy(c, int(std::lround(cx - rk)), int(std::lround(cy - rk)), int(2 * rk), int(2 * rk), int(rk), body);
    const Rgb ridge = play::mix(body, l.shadow(), l.dark ? 70 : 40);
    for (int i = 0; i < 72; i++) {
        const double turn = d.shown + i / 72.0;
        kit::line(c, ax(cx, rk - 12, turn), ay(cy, rk - 12, turn), ax(cx, rk - 4, turn), ay(cy, rk - 4, turn), 1.6,
                  ridge, 150);
    }
    const double dx = ax(cx, rk - 34, d.shown), dy = ay(cy, rk - 34, d.shown);
    dot(c, dx, dy + 1, 15, Rgb{255, 255, 255}, l.dark ? 20 : 120);
    dot(c, dx, dy, 15, play::mix(body, l.shadow(), l.dark ? 60 : 36));
    dot(c, dx, dy + 1, 13, play::mix(body, l.shadow(), l.dark ? 30 : 14));
    dot(c, dx, dy, 6, enabled ? l.accent : l.muted);
    if (!enabled) {
        dot(c, cx, cy, r + 1, l.background, 70);
    }
    // In the middle, what turning it changes (or, locked, why it does not turn).
    if (enabled || locked_text.empty()) {
        Numerals::draw(c, cx, cy - 34, 50, shown.empty() ? two(value) : shown, enabled ? l.ink : l.muted, 0);
        kit::text(c, font(), int(cx), int(cy + 44), unit, 20, l.muted, 0);
    } else {
        kit::text(c, font(), int(cx), font().centred(24, int(cy)), locked_text, 24, l.muted, 0);
    }
}

void ClockApp::bottom_timer(Canvas& c) {
    const auto& l = look();
    const bool locked = timer_state_ == TimerRunning || timer_state_ == TimerPaused;
    draw_dial(c, timer_dial_, !locked, timer_field_ ? timer_sec_ : timer_min_, tr(timer_field_ ? "seconds" : "minutes"),
              tr(timer_state_ == TimerRunning ? "Running" : "Paused"));
    // The two figures the dial sets; the one it turns is lit.
    for (int f = 0; f < 2; f++) {
        const Box b = timer_card(f);
        const bool lit = f == timer_field_ && !locked;
        play::card(c, l, b, lit && show_focus_);
        if (lit) {
            c.rounded_rect(b.x + 1, b.y + 1, b.w - 2, b.h - 2, 13, play::mix(l.panel, l.accent, 40));
        }
        kit::text(c, font(), b.x + 16, b.y + 26, tr(f ? "Seconds" : "Minutes"), 16, lit ? l.accent : l.muted);
        Numerals::draw(c, b.x + b.w - 20, b.y + 34, 46, two(f ? timer_sec_ : timer_min_), locked ? l.muted : l.ink, 1);
    }
    const char* go = timer_state_ == TimerRunning ? "Pause" : timer_state_ == TimerPaused ? "Resume" : "Start";
    button(c, timer_start_box(), tr(go), true, timer_press_[0], timer_set_ms() > 0 || locked);
    const bool undo = timer_state_ == TimerIdle && can_undo(UndoTimer);
    button(c, timer_reset_box(), tr(undo ? "Undo" : "Reset"), false, timer_press_[1],
           undo || timer_state_ != TimerIdle);
}

void ClockApp::bottom_stopwatch(Canvas& c) {
    const auto& l = look();
    const long e = sw_elapsed();

    struct Spec {
        const char* label;
        bool enabled;
        Rgb fill;
    };

    const bool undo = !sw_running_ && can_undo(UndoLaps);
    const Rgb stop = play::mix(bad, l.panel, l.dark ? 40 : 20);
    const Spec specs[3] = {{"Lap", sw_running_, play::mix(l.panel, l.line, l.dark ? 90 : 40)},
                           {sw_running_ ? "Stop" : (e ? "Resume" : "Start"), true, sw_running_ ? stop : l.accent},
                           {undo ? "Undo" : "Reset", undo || (!sw_running_ && (e || !laps_.empty())),
                            play::mix(l.panel, l.line, l.dark ? 90 : 40)}};
    for (int i = 0; i < 3; i++) {
        const Round b = sw_button(i);
        const double p = sw_press_[i];
        Rgb fill = specs[i].fill;
        if (!specs[i].enabled) {
            fill = play::mix(fill, l.background, 140);
        }
        round_button(c, b.cx, b.cy, b.r, fill, p);
        const Rgb ink = !specs[i].enabled ? l.muted : (i == 1 ? play::Look::ink_on(fill) : l.ink);
        // A long word (Zurücksetzen) steps down a size to stay clear of the rim.
        const std::string word = tr(specs[i].label);
        const int room = int(2 * b.r) - 28;
        int size = i == 1 ? 36 : 24;
        for (int smaller : {28, 24, 20, 16}) {
            if (smaller < size && font().measure(word, size) > room) {
                size = smaller;
            }
        }
        kit::text(c, font(), int(b.cx), font().centred(size, int(b.cy + 3 * p)), font().fit(word, size, room), size,
                  ink, 0);
    }
    // More laps than the list above shows: arrows for a finger.
    if (laps_most() > 0) {
        for (int i = 0; i < 2; i++) {
            const Box b = laps_arrow(i);
            const bool can = i ? laps_scroll_ < laps_most() : laps_scroll_ > 0;
            play::raised(c, l, b.x, b.y, b.w, b.h, 14, l.panel, 0);
            const double cx = b.x + b.w / 2.0, cy = b.y + b.h / 2.0, dy = i ? 5 : -5;
            const Rgb ink = can ? l.ink : play::mix(l.ink, l.panel, 170);
            kit::line(c, cx - 11, cy - dy, cx, cy + dy, 3, ink);
            kit::line(c, cx, cy + dy, cx + 11, cy - dy, 3, ink);
        }
    }
    // Under the buttons: the keys and what the laps add up to.
    kit::key_badge(c, l, font(), int(sw_button(0).cx) - 12, 352, "Y");
    kit::key_badge(c, l, font(), 308, 384, "A");
    kit::key_badge(c, l, font(), int(sw_button(2).cx) - 12, 352, "X");
    if (!laps_.empty()) {
        long best = -1, sum = 0;
        for (size_t i = 0; i < laps_.size(); i++) {
            const long d = laps_[i] - (i ? laps_[i - 1] : 0);
            sum += d;
            if (best < 0 || d < best) {
                best = d;
            }
        }
        const std::string s = fill(tr(laps_.size() == 1 ? "{0} lap" : "{0} laps"), std::to_string(laps_.size())) +
                              "  ·  " + fill(tr("fastest {0}"), stopwatch_text(best)) + "  ·  " +
                              fill(tr("average {0}"), stopwatch_text(sum / long(laps_.size())));
        kit::text(c, font(), 320, 446, s, 16, l.muted, 0);
    }
}

// What lies under `box` on `from` (the backdrop) copied into `into` (a canvas the size of the box, same scale).
void copy_under(const Canvas& from, const Box& box, Canvas& into) {
    const int x0 = from.to_px(box.x), y0 = from.to_px(box.y);
    const int w = std::min(into.pixel_w(), from.pixel_w() - x0), h = std::min(into.pixel_h(), from.pixel_h() - y0);
    for (int y = 0; y < h; y++) {
        std::copy_n(from.data() + size_t(y0 + y) * size_t(from.pixel_w()) + size_t(x0), size_t(std::max(0, w)),
                    into.data() + size_t(y) * size_t(into.pixel_w()));
    }
}

void ClockApp::bottom_alarms(Canvas& c) {
    const auto& l = look();
    const Box lb = alarm_list_box();
    const int n = int(alarms_.size());
    if (!n) {
        play::icon(c, l, Icon::Clock, 320, 196, 56, l.muted);
        kit::text(c, font(), 320, 274, tr("Add an alarm, then turn the dial to its time"), 20, l.muted, 0);
    }
    // The rows on a canvas of their own, so a row half scrolled out is cut at the list's edge.
    list_canvas_.resize_like(c, lb.w, lb.h);
    copy_under(c, lb, list_canvas_);
    const std::time_t t = wall_s();
    for (int i = 0; i < n; i++) {
        Box r = alarm_row(i);
        if (r.y + r.h < lb.y || r.y > lb.y + lb.h) {
            continue;
        }
        r.x -= lb.x, r.y -= lb.y;
        Canvas& d = list_canvas_;
        const Alarm& a = alarms_[size_t(i)];
        play::card(d, l, r, show_focus_ && i == alarm_focus_);
        const Rgb ink = a.on || a.snooze ? l.ink : l.muted;
        const int nw = int(Numerals::draw(d, r.x + 20, r.y + 14, 40, clock_text(a.hour, a.minute, l.twelve_hour), ink));
        if (l.twelve_hour) {
            kit::text(d, font(), r.x + 28 + nw, r.y + 52, am_pm(a.hour), 16, l.muted);
        }
        std::string sub = days_text(a.days);
        if (a.snooze) {
            sub = tr("Snoozed") + "  ·  " + sub;
        } else if (a.on) {
            const long when = next_ring(a, t);
            if (when) {
                sub += "  ·  " + until_text(when - long(t));
            }
        }
        const int size = font().measure(sub, 20) > 320 ? 16 : 20;
        kit::text(d, font(), r.x + 180, font().centred(size, r.y + r.h / 2), font().fit(sub, size, 320), size, l.muted);
        // The switch.
        const Box sw{r.x + r.w - 84, r.y + r.h / 2 - 18, 64, 36};
        const bool on = a.on || a.snooze;
        if (on) {
            play::raised(d, l, sw.x, sw.y, sw.w, sw.h, sw.h / 2, l.accent, 0, false);
        } else {
            play::sunken(d, l, sw, sw.h / 2);
        }
        const double kx = on ? sw.x + sw.w - 18 : sw.x + 18;
        dot(d, kx, sw.y + 18 + 1.5, 14, l.shadow(), 60);
        dot(d, kx, sw.y + 18, 14, Rgb{255, 255, 255});
    }
    // Soft edges where rows scroll under, and a bar when there are more than fit.
    if (alarm_list_.offset() > 1) {
        for (int k = 0; k < 10; k++) {
            list_canvas_.fill_rect(0, k, lb.w, 1, l.background, 220 - k * 22);
        }
    }
    if (alarm_list_.offset() < alarm_list_.max - 1) {
        for (int k = 0; k < 10; k++) {
            list_canvas_.fill_rect(0, lb.h - 1 - k, lb.w, 1, l.background, 220 - k * 22);
        }
    }
    if (n) {
        c.paste(list_canvas_, lb.x, lb.y);
    }
    if (alarm_list_.max > 0) {
        const double view = lb.h, total = view + alarm_list_.max;
        const int bh = std::max(28, int(view * view / total));
        const double at = std::clamp(alarm_list_.offset() / alarm_list_.max, 0.0, 1.0);
        c.rounded_rect(lb.x + lb.w - 5, lb.y + 4 + int((view - 8 - bh) * at), 3, bh, 1, l.muted, 160);
    }
    button(c, alarm_new_box(), "+  " + tr("New alarm"), true, 0, n < max_alarms);
    if (can_undo(UndoAlarm)) {
        const Box u = alarm_undo_box();
        button(c, u, "", false, 0);
        const std::string word = tr("Undo");
        const int size = font().measure(word, 20) > u.w - 20 ? 16 : 20;
        kit::text(c, font(), u.x + u.w / 2, font().centred(size, u.y + u.h / 2), font().fit(word, size, u.w - 16), size,
                  l.ink, 0);
    }
}

void ClockApp::bottom_editor(Canvas& c) {
    const auto& l = look();
    button(c, edit_cancel_box(), tr("Cancel"), false, 0);
    button(c, edit_save_box(), tr("Save"), true, 0);
    kit::text(c, font(), 320, font().centred(20, 32), tr(edit_ < 0 ? "New alarm" : "Edit alarm"), 20, l.ink, 0);
    {
        // The dial shows what it sets: 1-12 with the 12-hour clock (AM/PM beside it), 0-23 otherwise.
        const int v = edit_field_ ? draft_.minute : dial_hour();
        const std::string shown = edit_field_ || !l.twelve_hour ? "" : two(v == 0 ? 12 : v);
        draw_dial(c, alarm_dial_, true, v, tr(edit_field_ ? "minutes" : "hours"), "", shown);
    }
    for (int f = 0; f < 2; f++) {
        const Box b = edit_field_box(f);
        const bool lit = f == edit_field_ && edit_day_ < 0;
        play::card(c, l, b);
        if (lit) {
            c.rounded_rect(b.x + 1, b.y + 1, b.w - 2, b.h - 2, 13, play::mix(l.panel, l.accent, 40));
        }
        kit::text(c, font(), b.x + 14, b.y + 24, tr(f ? "Minute" : "Hour"), 16, lit ? l.accent : l.muted);
        int v = f ? draft_.minute : draft_.hour;
        if (!f && l.twelve_hour) {
            v = v % 12 == 0 ? 12 : v % 12;
        }
        Numerals::draw(c, b.x + b.w / 2.0, b.y + 38, 52, two(v), l.ink, 0);
    }
    int y = 236;
    if (l.twelve_hour) {
        // AM / PM as a switch of two halves.
        const bool pm = draft_.hour >= 12;
        for (int i = 0; i < 2; i++) {
            const Box b = edit_ampm_box(i);
            const bool on = (i == 1) == pm;
            play::raised(c, l, b.x, b.y, b.w, b.h, 14, on ? l.accent : l.panel, 0);
            kit::text(c, font(), b.x + b.w / 2, font().centred(20, b.y + b.h / 2), am_pm(i ? 12 : 0), 20,
                      on ? l.on_accent : l.ink, 0);
        }
        y = 260;
    }
    kit::text(c, font(), 488, y, days_text(draft_.days), 20, l.muted, 0);
    std::vector<kit::Hint> keys = {{"Y", tr("Repeat")}};
    if (l.twelve_hour) {
        keys.push_back({"SELECT", tr("AM/PM")});
    }
    kit::key_hints(c, l, font(), 488, y + 30, keys, 0, 16);
    if (edit_ >= 0) {
        button(c, edit_delete_box(), tr("Delete"), false, 0, true, play::mix(l.panel, bad, 50), true);
    }
    for (int i = 0; i < 7; i++) {
        const Box b = day_chip(i);
        const bool on = draft_.days & (1 << i);
        if (i == edit_day_) {
            c.rounded_rect(b.x - 4, b.y - 4, b.w + 8, b.h + 8, 18, l.accent);
            c.rounded_rect(b.x - 2, b.y - 2, b.w + 4, b.h + 4, 16, l.background);
        }
        play::raised(c, l, b.x, b.y, b.w, b.h, 14, on ? l.accent : l.panel, 0);
        kit::text(c, font(), b.x + b.w / 2, font().centred(20, b.y + b.h / 2), tr(day_short[i]), 20,
                  on ? l.on_accent : l.ink, 0);
    }
}

void ClockApp::bottom_ring(Canvas& c) {
    const auto& l = look();
    const bool alarm = ringing_ == RingAlarm;
    const Box second = ring_second_box(), stop = ring_stop_box();
    button(c, second,
           alarm ? tr("Snooze") + "  ·  " + fill(tr("{0} min"), std::to_string(snooze_minutes)) : tr("+1 minute"),
           false, 0);
    const double glow = animations() ? .5 + .5 * std::sin(pulse_ * 4) : 1;
    play::soft_round(c, stop.x - 4, stop.y - 4, stop.w + 8, stop.h + 8, 26, l.accent, int(40 + 50 * glow));
    play::raised(c, l, stop.x, stop.y, stop.w, stop.h, 24, l.accent);
    kit::text(c, font(), 320, font().centred(36, stop.y + stop.h / 2), tr("Stop"), 36, l.on_accent, 0);
}

} // namespace

int main(int argc, char** argv) {
    ClockApp app;
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        if (a == "--sun" && i + 1 < argc) {
            ClockApp::print_sun(std::strtod(argv[++i], nullptr));
            return 0;
        }
        if (a == "--zones") {
            const auto zones = load_zones();
            std::printf("zones %zu from %s\n", zones.size(), zoneinfo_dir().c_str());
            return 0;
        }
        if (a == "--page" && i + 1 < argc) {
            app.start_page = std::atoi(argv[++i]);
        } else if (a == "--now" && i + 1 < argc) {
            app.virtual_clock = true, app.start_wall = std::strtod(argv[++i], nullptr);
        } else if (a == "--frames") {
            app.virtual_clock = true;
        } else if ((a == "--sleep-at" || a == "--set-clock-at") && i + 1 < argc) {
            long step = 0, seconds = 0;
            if (std::sscanf(argv[++i], "%ld,%ld", &step, &seconds) == 2) {
                if (a == "--sleep-at") {
                    app.sleep_step = step, app.sleep_s = seconds;
                } else {
                    app.set_step = step, app.set_s = seconds;
                }
            }
        }
    }
    kit::Options options;
    options.title = "Clock";
    options.id = "clock";
    return kit::run(app, options, argc, argv);
}
