// SPDX-License-Identifier: GPL-3.0-or-later
// Snake for RG DS Core, a nod to the snake every old phone had. It began as the launcher's hidden game (five quick
// taps on the battery on Home's upper screen still open it, now as this app) and came to the Store as an app that
// ships with the system.
//
// The board fills the upper screen edge to edge; the lower one has the score, the speed (1 to 9), Walls and Classic
// screen (the old green phone display). Steer with the D-pad or the stick, or swipe on either screen. An apple the
// snake eats drops through the hinge into the score below. The game itself is snake_game.hpp.
//
// The snake glides between cells: the screen draws the last step in progress (the head travels from the cell it left
// to the one the game moved it to), so a turn shows the moment the game takes it, and the body is a shaded tube that
// tapers to the tail. Classic screen draws it the old way instead: cell by cell on a dot-matrix LCD whose pixels
// fade in and out a little late and cast a faint shadow on the glass behind them.
//
//   snake            the app (rgds-appkit; --frames/--shot/--press/--tap as the kit documents)
//   snake --seed N   tests: every game and the ready screen's snake start from this seed
//   snake --still    tests: the ready screen's snake waits instead of playing by itself
//   snake --autopilot  tests: a game in play steers itself (as the ready screen's snake does)
//   snake --report   print the game's state on exit (tests)
//
// Its state is the kit's state.ini: speed, walls, classic, best, best_walls, and the game in play (game, and
// game_best: the best before it), which waits paused at the next start. On the first start it takes the
// launcher's userdata/snake.ini (where the hidden game kept them) when there is one.
#include "snake_game.hpp"

#include "rgds/appkit.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace kit = rgds::appkit;
using kit::Box;
using kit::Button;
using kit::Canvas;
using kit::Icon;
using kit::Rgb;
using kit::Screen;

namespace {

// ---- layout ---------------------------------------------------------------------------------------------------
// The upper screen: 27 x 20 cells of 24 px are 648 x 480. The outer columns run 4 px past each side, so the grid
// reaches the edges with no margin.
constexpr int cell = 24;
constexpr int board_x = -4, board_y = 0;
constexpr int board_w = snake::cols * cell, board_h = snake::rows * cell;
constexpr int view_w = 640;
// The lower screen: the header, the score card, the speeds, two switches, the hints, the footer.
constexpr int card_y = 92, card_h = 112;
constexpr int speeds_y = 250, speed_w = 56, speed_h = 48;

inline int speed_x(int i) {
    return 36 + i * 64;
} // 1 to 9

constexpr int switches_y = 322, switch_w = 288, switch_h = 56;
constexpr int footer_y = 420, footer_h = 48, footer_w = 288;
constexpr std::array<int, 2> footer_x = {24, 328}; // Leave, Start
// Where an eaten apple lands: the score's digits.
constexpr Box score_box{44, card_y + 40, 40, 40};

// The old phone's display: pale green glass, dark green dots.
constexpr Rgb lcd{199, 240, 216}, lcd_ink{67, 82, 61};
const Rgb apple_red{222, 62, 58}, apple_cheek{176, 36, 40}, leaf{88, 176, 84}, stem{112, 72, 40}, shell{240, 168, 40},
    beetle_dark{64, 52, 46}, white{255, 255, 255};

// Digits three dots wide and five high, as the old phones drew their scores.
constexpr std::array<const char*, 10> digit_rows = {
    "####.##.##.####", ".#.##..#..#.###", "###..#####..###", "###..####..####", "#.##.####..#..#",
    "####..###..####", "####..####.####", "###..#..#..#..#", "####.#####.####", "####.####..####",
};
// The name in the same dots: S N A K E, each five wide and seven high.
constexpr std::array<std::array<const char*, 7>, 5> title_glyphs = {{
    {".####", "#....", "#....", ".###.", "....#", "....#", "####."},
    {"#...#", "##..#", "##..#", "#.#.#", "#..##", "#..##", "#...#"},
    {".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"},
    {"#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"},
    {"#####", "#....", "#....", "####.", "#....", "#....", "#####"},
}};
// Classic screen pictures in LCD dots (4 px, six to a cell): the apple fills a cell, the critter two, its legs
// taking turns.
constexpr std::array<const char*, 6> lcd_apple = {"...#..", ".####.", "######", "######", "######", ".####."};
constexpr std::array<const char*, 6> lcd_critter_a = {"#...####...#", ".#.######.#.", "..##.##.###.",
                                                      "############", ".#.######.#.", "#..#....#..#"};
constexpr std::array<const char*, 6> lcd_critter_b = {".#..####..#.", ".#.######.#.", "..##.##.###.",
                                                      "############", ".#.######.#.", ".#.#....#.#."};

Rgb blend(Rgb a, Rgb b, int percent) {
    return play::mix(a, b, std::clamp(percent, 0, 100) * 256 / 100);
}

std::string padded(int value, int digits) {
    std::string text = std::to_string(std::max(0, value));
    if (int(text.size()) < digits) {
        text.insert(0, size_t(digits) - text.size(), '0');
    }
    return text;
}

float smooth(float edge0, float edge1, float x) {
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.f, 1.f);
    return t * t * (3 - 2 * t);
}

// A pop that overshoots a little and settles, for things appearing.
float pop_in(float t) {
    if (t <= 0) {
        return 0;
    }
    if (t >= 1) {
        return 1;
    }
    return 1 + 2.2f * std::pow(t - 1, 3.f) + 1.2f * std::pow(t - 1, 2.f);
}

// One step of the snake between two cells, across the board's edge when it wraps.
std::pair<int, int> delta(snake::Cell from, snake::Cell to) {
    int dx = to.x - from.x, dy = to.y - from.y;
    if (dx > 1) {
        dx -= snake::cols;
    }
    if (dx < -1) {
        dx += snake::cols;
    }
    if (dy > 1) {
        dy -= snake::rows;
    }
    if (dy < -1) {
        dy += snake::rows;
    }
    return {dx, dy};
}

// Little square-wave tunes, as a phone buzzer would play them: (frequency Hz, milliseconds), 0 Hz a rest.
kit::Sound tune(std::initializer_list<std::pair<int, int>> notes) {
    const int rate = kit::audio_rate;
    kit::Sound out;
    for (const auto& [frequency, ms] : notes) {
        const size_t count = size_t(rate) * size_t(ms) / 1000, edge = size_t(rate) * 4 / 1000;
        double phase = 0;
        for (size_t i = 0; i < count; i++) {
            float v = 0;
            if (frequency > 0) {
                phase += double(frequency) / rate;
                if (phase >= 1) {
                    phase -= 1;
                }
                v = phase < .5 ? .2f : -.2f;
                // a few milliseconds of ramp each end, so the notes never click
                v *= std::min({1.f, float(i) / edge, float(count - i) / edge});
            }
            out.samples.push_back(v);
        }
    }
    return out;
}

// Milliseconds this machine has slept since it started: SDL's clock stands still through a suspend, so a game would not
// notice one. 0 where the system cannot say.
int64_t suspended_ms() {
#ifdef CLOCK_BOOTTIME
    timespec boot{}, awake{};
    if (!clock_gettime(CLOCK_BOOTTIME, &boot) && !clock_gettime(CLOCK_MONOTONIC, &awake)) {
        return (int64_t(boot.tv_sec) - awake.tv_sec) * 1000 + (boot.tv_nsec - awake.tv_nsec) / 1000000;
    }
#endif
    return 0;
}

// The launcher's userdata/snake.ini, where the hidden game kept its switches and best scores.
std::map<std::string, std::string> read_ini(const std::string& path) {
    std::map<std::string, std::string> out;
    std::ifstream in(path);
    for (std::string line; std::getline(in, line);) {
        const auto eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        out[line.substr(0, eq)] = line.substr(eq + 1);
    }
    return out;
}

} // namespace

class Snake : public kit::App {
public:
    enum class State {
        Ready,
        Playing,
        Paused,
        Over
    };
    uint32_t seed = 0;      // --seed: fixed games for tests
    bool still = false;     // --still: the ready screen's snake waits
    bool autopilot = false; // --autopilot: a game in play steers itself

    void load(const kit::Store& s) override {
        level_ = std::clamp(int(s.integer("speed", 5)), 1, snake::levels);
        walls_ = s.integer("walls", 0) == 1;
        classic_ = s.integer("classic", 0) == 1;
        best_ = {std::max(0, int(s.integer("best", 0))), std::max(0, int(s.integer("best_walls", 0)))};
        if (!s.has("imported")) {
            import_launcher(s.has("speed"));
        }
        // A game left in play waits paused where it was.
        if (game_.from(s.get("game"))) {
            resumed_ = true;
            state_ = State::Paused;
            level_ = game_.level;
            walls_ = game_.walls;
            int& best = best_[walls_ ? 1 : 0];
            best = std::clamp(int(s.integer("game_best", best)), 0, best); // so beating it is news when the game ends
        }
    }

    void save(kit::Store& s) const override {
        s.set("speed", level_);
        s.set("walls", walls_);
        s.set("classic", classic_);
        // A game in play is kept, and its score counts already.
        std::array<int, 2> best = best_;
        if (state_ == State::Playing || state_ == State::Paused) {
            int& mine = best[walls_ ? 1 : 0];
            s.set("game", game_.text());
            s.set("game_best", mine);
            mine = std::max(mine, game_.score);
        } else {
            s.erase("game");
            s.erase("game_best");
        }
        s.set("best", best[0]);
        s.set("best_walls", best[1]);
        s.set("imported", true);
    }

    void update(const kit::Input& in, double) override {
        const uint32_t t = now();
        const int64_t slept = suspended_ms();
        if (!started_) {
            started_ = true;
            last_step_ms_ = t;
            slept_ = slept;
            if (resumed_) {
                step_at_ = food_at_ = t;
                shown_score_ = game_.score;
            } else {
                demo(t);
            }
            attract_from_ = t;
            redraw();
        }
        if (in.any()) {
            attract_from_ = t;
        }
        // A long gap (the lid shut, the handheld asleep): a game in play waits where it was. By the clocks, as the
        // kit's dt stops at a tenth of a second.
        const bool gap = t - last_step_ms_ > 500 || slept - slept_ > 500;
        slept_ = slept;
        if (gap && state_ == State::Playing) {
            const uint32_t step = uint32_t(snake::step_ms(game_.level));
            paused_into_ = std::min(step, last_step_ms_ >= step_at_ ? last_step_ms_ - step_at_ : 0u);
            state_ = State::Paused;
            save_soon();
            redraw();
        }
        keys(in);
        touch_bottom(in);
        touch_top(in);
        const bool moving = tick(t);
        last_step_ms_ = t;
        if (moving) {
            animate();
            redraw(Screen::Top);
        }
    }

    void draw_top(Canvas& c) override;
    void draw_bottom(Canvas& c) override;

    void report() const {
        static const char* names[] = {"ready", "playing", "paused", "over"};
        static const char* ways[] = {"up", "down", "left", "right"};
        std::printf("snake: state=%s score=%d shown=%d best=%d best_walls=%d level=%d walls=%d classic=%d steps=%d "
                    "length=%d landed=%d dir=%s\n",
                    names[int(state_)], game_.score, shown_score_, best_[0], best_[1], level_, walls_ ? 1 : 0,
                    classic_ ? 1 : 0, game_.steps, int(game_.body.size()), landed_, ways[int(game_.heading())]);
    }

private:
    // The game and its screen state.
    snake::Game game_;
    State state_ = State::Ready;
    int level_ = 5;
    bool walls_ = false, classic_ = false;
    std::array<int, 2> best_{}; // edges wrap, walls
    bool new_best_ = false, card_shown_ = true, started_ = false, resumed_ = false;
    uint32_t step_at_ = 0, over_at_ = 0, food_at_ = 0, last_step_ms_ = 0;
    // A paused game remembers how far into its step it was, so the glide carries on from there.
    uint32_t paused_into_ = 0;

    int64_t slept_ = 0;
    // The ready screen's snake plays for a while after the last touch or button, then holds still (nothing is drawn).
    static constexpr uint32_t attract_ms = 30000;
    uint32_t attract_from_ = 0;
    // Speed or Walls pressed while a game is paused: asked first, as the game ends there.
    bool asking_ = false, asked_walls_ = false;
    int asked_level_ = 5;
    // Which directions were down at the last step, so only a new press steers (the kit's D-pad repeats while held).
    std::array<bool, 4> steering_{};

    // Effects that wait for the glide: an apple is eaten when the head reaches it on screen, a step after the game
    // ate it, and the sound, the buzz, the crumbs, the score bubble and the drop to the score below come then.
    struct Pending {
        uint32_t at;
        int kind; // 0 apple, 1 critter, 2 a piece of the snake bursting at the end
        float x, y;
        int value;
        bool quiet; // the ready screen's snake makes crumbs, never a sound
    };

    std::vector<Pending> pending_;

    struct Particle {
        float x, y, vx, vy, size;
        Rgb colour;
        uint32_t born;
        int life;
    };

    std::vector<Particle> particles_;

    struct Pop {
        float x, y;
        int value;
        uint32_t born;
    };

    std::vector<Pop> pops_;
    // What was eaten on the last step, still drawn shrinking into the mouth while the head glides up to it.
    int eaten_step_ = -1;
    bool eaten_bonus_ = false, eaten_facing_left_ = false;
    snake::Cell eaten_cell_{};
    // The score below counts what has landed there; `generation_` tells a new game from the flights of the last.
    int shown_score_ = 0, landed_ = 0;
    uint32_t generation_ = 0, score_pulse_at_ = 0;
    bool score_pulse_ = false;
    // Touch: a swipe on either screen steers; on the lower one a tap may press a button instead.
    int button_ = -1, anchor_x_ = 0, anchor_y_ = 0;
    bool swiped_ = false;
    bool top_down_ = false, top_swiped_ = false;
    int top_x_ = 0, top_y_ = 0;
    // Drawing caches: the board (checkerboard or LCD glass) at the panel's size, and which panel pixels are the
    // LCD's glass between its dots.
    Canvas board_;
    uint64_t board_key_ = ~0ull;
    std::vector<uint8_t> gap_col_, gap_row_;
    float gap_scale_ = 0;
    bool lcd_ = false; // fills go through the LCD's dots (Classic screen, on the board)

    // ---- the game ----------------------------------------------------------------------------------------------
    uint32_t seed_for(uint32_t t, uint32_t mul, uint32_t add) const { return seed ? seed : t * mul + add; }

    void demo(uint32_t t) {
        state_ = State::Ready;
        game_.reset(4, walls_, seed_for(t, 2246822519u, 7));
        step_at_ = t;
        food_at_ = t;
        eaten_step_ = -1;
        pending_.clear();
        generation_++;
        shown_score_ = 0;
    }

    void start() {
        const uint32_t t = now();
        game_.reset(level_, walls_, seed_for(t, 2654435761u, 1));
        state_ = State::Playing;
        step_at_ = t;
        food_at_ = t;
        eaten_step_ = -1;
        new_best_ = false;
        pending_.clear();
        pops_.clear();
        generation_++;
        shown_score_ = 0;
        haptic(Haptic::Select);
        sound(0);
        redraw();
    }

    void hold() {
        if (state_ != State::Playing) {
            return;
        }
        const uint32_t step = uint32_t(snake::step_ms(game_.level));
        paused_into_ = std::min(step, now() - step_at_);
        state_ = State::Paused;
        save_soon();
        redraw();
    }

    void resume() {
        state_ = State::Playing;
        step_at_ = now() - paused_into_;
        redraw();
    }

    void turn(snake::Dir d) {
        if (asking_) {
            return;
        }
        switch (state_) {
        case State::Ready:
            start();
            break;
        case State::Paused:
            resume();
            break;
        case State::Over:
            return; // a direction never restarts by itself: A does
        case State::Playing:
            break;
        }
        game_.turn(d);
    }

    // One press of A or Start.
    void go() {
        if (asking_) {
            return answer(true);
        }
        switch (state_) {
        case State::Ready:
            start();
            break;
        case State::Playing:
            hold();
            sound(6);
            break;
        case State::Paused:
            resume();
            break;
        case State::Over:
            if (card_shown_ && now() - over_at_ >= 600) {
                start(); // not off the press that was still steering
            }
            break;
        }
        redraw();
    }

    // B: keeps the game that was asked about, pauses a game in play, else leaves (a paused game is kept).
    void back() {
        if (asking_) {
            answer(false);
        } else if (state_ == State::Playing) {
            go();
        } else {
            quit();
        }
    }

    // The answer to "End this game?": its score counts and the ready screen has the new speed or walls, or it stays.
    void answer(bool end) {
        asking_ = false;
        if (end) {
            int& best = best_[walls_ ? 1 : 0];
            best = std::max(best, game_.score);
            level_ = asked_level_;
            walls_ = asked_walls_;
            demo(now());
            save_soon();
        }
        haptic(end ? Haptic::Select : Haptic::Back);
        redraw();
    }

    // Speed and Walls are for the next game: changed while one is paused, it asks before that game ends.
    void set(int speed, bool walls, bool classic) {
        if (state_ == State::Playing || asking_) {
            return;
        }
        speed = std::clamp(speed, 1, snake::levels);
        const bool changed = speed != level_ || walls != walls_;
        if (changed && state_ == State::Paused) {
            asking_ = true;
            asked_level_ = speed;
            asked_walls_ = walls;
            haptic(Haptic::Open);
            redraw();
            return;
        }
        level_ = speed;
        walls_ = walls;
        if (classic != classic_) {
            classic_ = classic;
            haptic(classic ? Haptic::On : Haptic::Off);
        } else if (changed) {
            haptic(Haptic::Detent);
        }
        if (changed && state_ == State::Ready) {
            game_.walls = walls;
        }
        save_soon();
        redraw();
    }

    // 0 start, 1 apple, 2 critter shows, 3 critter caught, 4 over, 5 over with a new best, 6 pause.
    void sound(int kind) {
        static const std::array<kit::Sound, 7> tunes = {
            tune({{660, 50}, {990, 70}}),
            tune({{1320, 30}, {1760, 40}}),
            tune({{1568, 30}, {0, 25}, {1568, 30}}),
            tune({{1047, 40}, {1319, 40}, {1568, 40}, {2093, 90}}),
            tune({{150, 60}, {440, 90}, {330, 90}, {220, 220}}),
            tune({{150, 60}, {523, 80}, {659, 80}, {784, 80}, {1047, 240}}),
            tune({{880, 40}}),
        };
        play_sound(tunes[size_t(std::clamp(kind, 0, 6))]);
    }

    // How far the last step has got on screen, 0 to 1 (with Animations off it is always there).
    float progress(uint32_t t) const {
        if (game_.steps == 0 || state_ == State::Over || !animations()) {
            return 1;
        }
        const float step = float(snake::step_ms(game_.level));
        const float into = state_ == State::Paused ? float(paused_into_) : float(t - step_at_);
        return std::clamp(into / step, 0.f, 1.f);
    }

    // The end of a game in the normal look: a shake, then the snake bursts from the head down, then the card.
    int card_ms() const {
        if (classic_ || !animations()) {
            return 1000;
        }
        const int n = int(game_.body.size()), each = std::max(16, 700 / std::max(1, n));
        return std::min(1500, 320 + each * n + 200);
    }

    void burst(float x, float y, int count, Rgb c, float speed, float size, uint32_t t) {
        if (!animations()) {
            return;
        }
        for (int i = 0; i < count; i++) {
            const float angle = float(game_.random() % 6283) / 1000.f,
                        pace = speed * (.4f + float(game_.random() % 600) / 1000.f);
            particles_.push_back({x, y, std::cos(angle) * pace, std::sin(angle) * pace - speed * .35f,
                                  size * (.6f + float(game_.random() % 500) / 1000.f), c, t,
                                  420 + int(game_.random() % 260)});
        }
    }

    // An eaten apple (or critter) drops through the hinge into the score below, which counts it when it lands.
    void drop(float x, float y, int kind, int value) {
        kit::Flight f;
        f.from_screen = Screen::Top;
        f.from = {int(x) - cell / 2, int(y) - cell / 2, cell, cell};
        f.to_screen = Screen::Bottom;
        f.to = score_box;
        f.seconds = .62;
        f.arc = x > 320 ? -70 : 70;
        const bool classic = classic_;
        f.draw = [this, kind, classic](Canvas& c, const Box& at, double t) {
            const float cx = at.x + at.w / 2.f, cy = at.y + at.h / 2.f, k = float(at.w) / cell * (1 - .3f * float(t));
            if (classic) {
                const int dot = std::max(2, int(std::lround(4 * k)));
                c.rounded_rect(int(cx) - 3 * dot - 3, int(cy) - 3 * dot - 3, 6 * dot + 6, 6 * dot + 6, 5, lcd);
                for (int row = 0; row < 6; row++) {
                    for (int col = 0; col < 6; col++) {
                        if (lcd_apple[size_t(row)][col] == '#') {
                            c.fill_rect(int(cx) - 3 * dot + col * dot, int(cy) - 3 * dot + row * dot, dot - 1, dot - 1,
                                        lcd_ink);
                        }
                    }
                }
            } else if (kind == 1) {
                critter(c, cx - 6 * k, cy, false, k * .8f, 255, now());
            } else {
                apple(c, cx, cy, k);
            }
        };
        const uint32_t generation = generation_;
        f.landed = [this, generation, value]() {
            if (generation != generation_) {
                return;
            }
            shown_score_ += value;
            landed_++;
            score_pulse_ = true;
            score_pulse_at_ = now();
            redraw(Screen::Bottom);
        };
        fly(std::move(f));
    }

    // One step of time: the game's steps that are due, the effects whose moment has come. True while anything moves.
    bool tick(uint32_t t) {
        auto& g = game_;
        const bool live = state_ == State::Playing,
                   attract = state_ == State::Ready && !still && t - attract_from_ < attract_ms;
        if (live || attract) {
            const uint32_t step = uint32_t(snake::step_ms(g.level));
            // A long stall (a slow frame) never fires a burst of steps: the snake carries on from now.
            if (t - step_at_ > step * 3) {
                step_at_ = t - step;
            }
            while ((state_ == State::Playing || (state_ == State::Ready && attract)) && t - step_at_ >= step) {
                step_at_ += step;
                const bool demo_step = state_ == State::Ready;
                if (demo_step || autopilot) {
                    g.autopilot();
                }
                const int before = g.score;
                const snake::Cell bonus = g.bonus;
                const bool facing = g.bonus_facing_left;
                const unsigned events = g.step();
                if (events & (snake::Ate | snake::AteBonus)) {
                    // Eaten when the head gets there on screen, at the end of this step.
                    const bool critter_eaten = events & snake::AteBonus;
                    eaten_step_ = g.steps;
                    eaten_bonus_ = critter_eaten;
                    eaten_cell_ = critter_eaten ? bonus : g.ate_cell;
                    eaten_facing_left_ = facing;
                    const float x = float(board_x + g.ate_cell.x * cell + cell / 2),
                                y = float(board_y + g.ate_cell.y * cell + cell / 2);
                    pending_.push_back({step_at_ + (animations() ? step * 85 / 100 : 0), critter_eaten ? 1 : 0, x, y,
                                        g.score - before, demo_step});
                    if (events & snake::Ate) {
                        food_at_ = step_at_ + step;
                    }
                }
                if ((events & snake::BonusShown) && !demo_step) {
                    sound(2);
                }
                if (g.over && demo_step) {
                    demo(t);
                    break;
                }
                if (g.over) {
                    over(t);
                }
            }
        }
        // The effects whose moment has come.
        for (size_t i = 0; i < pending_.size();) {
            const auto p = pending_[i];
            if (int32_t(t - p.at) < 0) {
                i++;
                continue;
            }
            pending_.erase(pending_.begin() + long(i));
            if (p.kind == 2) {
                const float share = float(p.value) / float(std::max<size_t>(1, g.body.size()));
                burst(p.x, p.y, 5, blend(look().accent, look().slot, int(40 * share)), 140, 5, t);
                if (p.value % 4 == 0 && !p.quiet) {
                    haptic(Haptic::Detent);
                }
                continue;
            }
            if (!classic_) {
                if (p.kind == 0) {
                    burst(p.x, p.y, 9, apple_red, 190, 4.2f, t);
                    burst(p.x, p.y, 3, leaf, 150, 3.2f, t);
                } else {
                    burst(p.x, p.y, 16, shell, 240, 4.5f, t);
                    burst(p.x, p.y, 6, white, 260, 2.5f, t);
                }
            }
            if (!p.quiet) {
                if (animations()) {
                    pops_.push_back({p.x, p.y - 10, p.value, t});
                }
                sound(p.kind == 0 ? 1 : 3);
                haptic(p.kind == 0 ? Haptic::Tick : Haptic::Favourite);
                drop(p.x, p.y, p.kind, p.value);
            }
        }
        particles_.erase(std::remove_if(particles_.begin(), particles_.end(),
                                        [&](const Particle& p) { return int(t - p.born) >= p.life; }),
                         particles_.end());
        pops_.erase(std::remove_if(pops_.begin(), pops_.end(), [&](const Pop& p) { return t - p.born >= 800; }),
                    pops_.end());
        if (score_pulse_ && t - score_pulse_at_ >= 320) {
            score_pulse_ = false;
            redraw(Screen::Bottom);
        } else if (score_pulse_) {
            redraw(Screen::Bottom);
        }
        bool moving = live || attract || !pending_.empty() || !particles_.empty() || !pops_.empty() ||
                      (animations() && t - food_at_ < 400) || score_pulse_;
        if (state_ == State::Over && !card_shown_) {
            if (int(t - over_at_) >= card_ms()) {
                card_shown_ = true;
                redraw();
            }
            moving = true;
        }
        return moving;
    }

    void over(uint32_t t) {
        auto& g = game_;
        state_ = State::Over;
        over_at_ = t;
        card_shown_ = false;
        pending_.clear();
        int& best = best_[walls_ ? 1 : 0];
        new_best_ = g.score > best;
        if (new_best_) {
            best = g.score;
        }
        save_soon(); // the kept game goes too
        // What was still on its way down (or still to be eaten on screen) counts at once: the card below shows the
        // whole score, and a drop still in the air lands without counting twice.
        shown_score_ = g.score;
        generation_++;
        sound(new_best_ || g.won ? 5 : 4);
        haptic(Haptic::Error);
        if (!classic_ && animations()) {
            // Each piece of the snake bursts in turn, from the head down, once the shake has settled.
            const int n = int(g.body.size()), each = std::max(16, 700 / std::max(1, n));
            for (int k = 0; k < n; k++) {
                pending_.push_back({t + 320 + uint32_t(each * k), 2,
                                    float(board_x + g.body[size_t(k)].x * cell + cell / 2),
                                    float(board_y + g.body[size_t(k)].y * cell + cell / 2), k, true});
            }
        }
        redraw();
    }

    // ---- input -------------------------------------------------------------------------------------------------
    void keys(const kit::Input& in) {
        // The D-pad (and the stick) on a diagonal: the way that turns the snake wins, so a sloppy press still turns it.
        // Only a new press counts: a direction still held repeats, which would turn the snake back while the thumb rolls
        // on to the next one, and end a pause at once.
        std::array<bool, 4> fresh{};
        for (int i = 0; i < 4; i++) {
            const Button b = Button(int(Button::Up) + i);
            fresh[size_t(i)] = in.pressed(b) && (!steering_[size_t(i)] || in.released(b));
            steering_[size_t(i)] = in.held(b);
        }
        const bool up = fresh[0], down = fresh[1], left = fresh[2], right = fresh[3];
        const bool across = left || right, along = up || down;
        if (across || along) {
            const bool turn_across = across && (!along || snake::vertical(game_.heading()));
            turn(turn_across ? (left ? snake::Dir::Left : snake::Dir::Right)
                             : (up ? snake::Dir::Up : snake::Dir::Down));
            redraw();
        }
        if (in.pressed(Button::A) || in.pressed(Button::Start)) {
            go();
        }
        if (in.pressed(Button::B)) {
            back();
        }
        if (in.pressed(Button::L)) {
            set(level_ - 1, walls_, classic_);
        }
        if (in.pressed(Button::R)) {
            set(level_ + 1, walls_, classic_);
        }
        if (in.pressed(Button::Y)) {
            set(level_, !walls_, classic_);
        }
        if (in.pressed(Button::X)) {
            set(level_, walls_, !classic_);
        }
    }

    // A swipe of 22 px turns the snake, then counts again from there, so one long stroke can turn twice.
    bool swipe(int& ax, int& ay, int x, int y) {
        const int dx = x - ax, dy = y - ay;
        if (std::max(std::abs(dx), std::abs(dy)) < 22) {
            return false;
        }
        if (std::abs(dx) > std::abs(dy)) {
            turn(dx < 0 ? snake::Dir::Left : snake::Dir::Right);
        } else {
            turn(dy < 0 ? snake::Dir::Up : snake::Dir::Down);
        }
        ax = x;
        ay = y;
        redraw();
        return true;
    }

    void touch_top(const kit::Input& in) {
        const auto& f = in.top_touch;
        if (f.began) {
            top_down_ = true;
            top_swiped_ = false;
            top_x_ = f.start_x;
            top_y_ = f.start_y;
        }
        if (!top_down_) {
            return;
        }
        if ((f.down || f.ended) && swipe(top_x_, top_y_, f.x, f.y)) {
            top_swiped_ = true;
        }
        if (f.ended) {
            top_down_ = false;
            // A plain tap on the board starts, carries on or plays again; it never ends the game asked about.
            if (!top_swiped_ && asking_) {
                back();
            } else if (!top_swiped_ && state_ != State::Playing) {
                go();
            }
        }
    }

    int button_at(int x, int y) const {
        if (x < 84 && y < 78) {
            return 0;
        }
        if (y >= footer_y - 8) {
            return x < 320 ? 1 : 2;
        }
        if (state_ == State::Playing || asking_) {
            return -1; // the rest of the screen steers
        }
        for (int i = 0; i < snake::levels; i++) {
            if (x >= speed_x(i) - 4 && x < speed_x(i) + speed_w + 4 && y >= speeds_y - 6 &&
                y < speeds_y + speed_h + 6) {
                return 10 + i;
            }
        }
        if (y >= switches_y - 6 && y < switches_y + switch_h + 6) {
            return x < 320 ? 20 : 21;
        }
        return -1;
    }

    void touch_bottom(const kit::Input& in) {
        const auto& f = in.touch;
        if (f.began) {
            button_ = button_at(f.start_x, f.start_y);
            anchor_x_ = f.start_x;
            anchor_y_ = f.start_y;
            swiped_ = false;
            redraw(Screen::Bottom);
        }
        if (f.down || f.ended) {
            // Off a speed or a switch by a swipe: it steers instead. The header and footer buttons stay buttons.
            if (button_ >= 10 && std::max(std::abs(f.x - anchor_x_), std::abs(f.y - anchor_y_)) >= 22) {
                button_ = -1;
                redraw(Screen::Bottom);
            }
            if (button_ < 0 && swipe(anchor_x_, anchor_y_, f.x, f.y)) {
                swiped_ = true;
            }
        }
        if (!f.ended) {
            return;
        }
        const int b = button_;
        button_ = -1;
        redraw(Screen::Bottom);
        if (b < 0 || button_at(f.x, f.y) != b) {
            return;
        }
        haptic(Haptic::Key);
        if (b == 0 || b == 1) {
            back();
        } else if (b == 2) {
            go();
        } else if (b >= 10 && b < 10 + snake::levels) {
            set(b - 9, walls_, classic_);
        } else if (b == 20) {
            set(level_, !walls_, classic_);
        } else if (b == 21) {
            set(level_, walls_, !classic_);
        }
    }

    // ---- import --------------------------------------------------------------------------------------------------
    // The hidden game in the launcher kept its switches and best scores in userdata/snake.ini: taken once, the best
    // scores kept whichever is higher, the switches only when this app has none of its own yet.
    void import_launcher(bool have_own) {
        const char* data = std::getenv("RGDS_DATA");
        if (!data || !*data) {
            return;
        }
        // snake.ini was the owner's: another profile starts with its own scores (RGDS_PLAYER_DATA, 2026-12-03).
        const auto trimmed = [](std::string p) {
            while (p.size() > 1 && p.back() == '/') {
                p.pop_back();
            }
            return p;
        };
        if (const char* player = std::getenv("RGDS_PLAYER_DATA");
            player && *player && trimmed(player) != trimmed(data)) {
            return;
        }
        const auto old = read_ini(std::string(data) + "/snake.ini");
        if (old.empty()) {
            return;
        }
        const auto number = [&](const char* key, int fallback) {
            const auto found = old.find(key);
            return found == old.end() || found->second.empty() ? fallback : std::atoi(found->second.c_str());
        };
        if (!have_own) {
            level_ = std::clamp(number("speed", level_), 1, snake::levels);
            walls_ = number("walls", walls_ ? 1 : 0) == 1;
            classic_ = number("classic", classic_ ? 1 : 0) == 1;
        }
        best_[0] = std::max(best_[0], number("best", 0));
        best_[1] = std::max(best_[1], number("best_walls", 0));
        save_soon();
    }

    // ---- drawing -------------------------------------------------------------------------------------------------
    // A filled, anti-aliased disc at layout x, y with layout radius r.
    static void disc(Canvas& c, float x, float y, float r, Rgb col, int alpha = 255) {
        if (r <= .2f || alpha <= 0) {
            return;
        }
        const double k = c.scale();
        const double px = x * k, py = y * k, pr = r * k;
        const int x0 = std::max(0, int(std::floor(px - pr - 1))),
                  x1 = std::min(c.pixel_w() - 1, int(std::ceil(px + pr + 1)));
        const int y0 = std::max(0, int(std::floor(py - pr - 1))),
                  y1 = std::min(c.pixel_h() - 1, int(std::ceil(py + pr + 1)));
        const double inner = pr > .5 ? (pr - .5) * (pr - .5) : 0, outer = (pr + .5) * (pr + .5);
        alpha = std::min(alpha, 255);
        for (int yy = y0; yy <= y1; yy++) {
            const double dy = yy + .5 - py;
            for (int xx = x0; xx <= x1; xx++) {
                const double dx = xx + .5 - px, d2 = dx * dx + dy * dy;
                if (d2 >= outer) {
                    continue;
                }
                if (d2 <= inner) {
                    c.put_px(xx, yy, col, alpha);
                } else {
                    c.put_px(xx, yy, col, int(alpha * (pr + .5 - std::sqrt(d2))));
                }
            }
        }
    }

    // Which panel pixels are the LCD's glass between its 3 px dots (every fourth layout pixel from the board's corner).
    void gaps(const Canvas& c) {
        if (gap_scale_ == c.scale() && int(gap_col_.size()) == c.pixel_w() && int(gap_row_.size()) == c.pixel_h()) {
            return;
        }
        gap_scale_ = c.scale();
        gap_col_.assign(size_t(c.pixel_w()), 0);
        gap_row_.assign(size_t(c.pixel_h()), 0);
        for (int x = 0; x < c.pixel_w(); x++) {
            gap_col_[size_t(x)] = ((int(std::floor((x + .5) / c.scale())) - board_x) % 4 + 4) % 4 == 3;
        }
        for (int y = 0; y < c.pixel_h(); y++) {
            gap_row_[size_t(y)] = ((int(std::floor((y + .5) / c.scale())) - board_y) % 4 + 4) % 4 == 3;
        }
    }

    // A rectangle; on the Classic screen's board it is lit LCD dots (the glass between them shows a little of it).
    void fill(Canvas& c, int x, int y, int w, int h, Rgb col, int alpha = 255) {
        if (alpha <= 0 || w <= 0 || h <= 0) {
            return;
        }
        if (!lcd_) {
            c.fill_rect(x, y, w, h, col, std::min(alpha, 255));
            return;
        }
        gaps(c);
        const int x0 = std::max(0, c.to_px(x)), x1 = std::min(c.pixel_w(), c.to_px(x + w));
        const int y0 = std::max(0, c.to_px(y)), y1 = std::min(c.pixel_h(), c.to_px(y + h));
        const int a = std::min(alpha, 255), glass = a * 105 / 255;
        for (int yy = y0; yy < y1; yy++) {
            for (int xx = x0; xx < x1; xx++) {
                c.put_px(xx, yy, col, gap_row_[size_t(yy)] || gap_col_[size_t(xx)] ? glass : a);
            }
        }
    }

    // A lit LCD dot block: the dark dots, and their faint shadow on the glass behind, 2 px down and right.
    void lit(Canvas& c, int x, int y, int w, int h, int alpha) {
        fill(c, x + 2, y + 2, w, h, lcd_ink, alpha * 45 / 255);
        fill(c, x, y, w, h, lcd_ink, alpha);
    }

    // A number in the phone's digits, its top-left at (x, y); each digit 3 dots and a gap of one. Returns the width.
    int digits(Canvas& c, const std::string& text, int x, int y, int dot, Rgb ink, int alpha = 255) {
        int at = x;
        const int gap = dot >= 4 ? std::max(1, dot / 5) : 0; // the dots stand a hair apart, as on an LCD
        for (char ch : text) {
            if (ch >= '0' && ch <= '9') {
                const char* rows = digit_rows[size_t(ch - '0')];
                for (int i = 0; i < 15; i++) {
                    if (rows[i] == '#') {
                        fill(c, at + (i % 3) * dot, y + (i / 3) * dot, dot - gap, dot - gap, ink, alpha);
                    }
                }
            } else if (ch == '+') {
                fill(c, at, y + 2 * dot, 3 * dot - gap, dot - gap, ink, alpha);
                fill(c, at + dot, y + dot, dot - gap, 3 * dot - gap, ink, alpha);
            }
            at += 4 * dot;
        }
        return at - x - dot;
    }

    // A glossy apple centred on (x, y): its shadow, a darker cheek, a highlight, the stem and a leaf.
    void apple(Canvas& c, float x, float y, float k) const {
        if (k <= .02f) {
            return;
        }
        k *= cell / 16.f;
        const auto& l = look();
        disc(c, x + 2, y + 4, 6.2f * k, l.shadow(), l.dark ? 90 : 45);
        disc(c, x, y + .5f, 6.8f * k, apple_red);
        disc(c, x + 1.5f * k, y + 2 * k, 4.6f * k, apple_cheek, 110);
        disc(c, x - 2.3f * k, y - 1.8f * k, 2.1f * k, white, 175);
        c.fill_rect(int(x - k), int(y - 8.5f * k), std::max(1, int(2 * k)), std::max(1, int(4 * k)), stem);
        disc(c, x + 2.8f * k, y - 7 * k, 2.4f * k, leaf);
    }

    // The critter: a little beetle two cells long, walking on six legs, its head the way it last went.
    void critter(Canvas& c, float x, float y, bool left, float k, int alpha, uint32_t t) const {
        if (k <= .02f || alpha <= 0) {
            return;
        }
        k *= cell / 16.f;
        const auto& l = look();
        const float f = left ? -1 : 1;
        disc(c, x - 4 * k + 3, y + 4, 7 * k, l.shadow(), l.dark ? 80 : 40);
        disc(c, x + 4 * k + 3, y + 4, 7 * k, l.shadow(), l.dark ? 80 : 40);
        // Legs: three a side, each pair stepping as the other rests.
        const double leg = k > 1.2f ? 2 : 1.2;
        for (int i = -1; i <= 1; i++) {
            const float lift = ((t / 110) + uint32_t(i + 1)) % 2 ? 2.f : -1.f;
            const float lx = x + i * 6 * k;
            kit::line(c, lx, y, lx + lift, y - 9 * k, leg, beetle_dark, alpha);
            kit::line(c, lx, y, lx - lift, y + 9 * k, leg, beetle_dark, alpha);
        }
        // Antennae, ahead of the head.
        const float hx = x + f * 11 * k;
        kit::line(c, hx, y - 2, hx + f * 6 * k, y - 6 * k, leg * .8, beetle_dark, alpha);
        kit::line(c, hx, y + 2, hx + f * 6 * k, y + 6 * k, leg * .8, beetle_dark, alpha);
        disc(c, x - 4 * k, y, 7 * k, shell, alpha);
        disc(c, x + 4 * k, y, 7 * k, shell, alpha);
        c.fill_rect(int(x - 10 * k), int(y), int(18 * k), 1, beetle_dark, alpha * 3 / 4); // where the wings meet
        disc(c, x - 4 * k, y - 3.2f * k, 1.7f * k, beetle_dark, alpha);
        disc(c, x + 3 * k, y + 3.4f * k, 1.7f * k, beetle_dark, alpha);
        disc(c, x + 1 * k, y - 3.4f * k, 1.4f * k, beetle_dark, alpha);
        disc(c, x - 5 * k, y + 3.2f * k, 1.4f * k, beetle_dark, alpha);
        disc(c, x - 3 * k, y - 4.5f * k, 2 * k, white, alpha / 2); // the shell's shine
        disc(c, hx, y, 4.3f * k, beetle_dark, alpha);
        disc(c, hx + f * 1.5f * k, y - 1.8f * k, 1.1f * k, white, alpha);
        disc(c, hx + f * 1.5f * k, y + 1.8f * k, 1.1f * k, white, alpha);
    }

    void body(Canvas& c, float ox, float oy, uint32_t t);
    void body_lcd(Canvas& c, int ox, int oy, uint32_t t);
    void board(Canvas& c);
    void ground(Canvas& c);
    void card(Canvas& c);

    void sparkle(Canvas& c, float x, float y, float r, Rgb col) const {
        kit::line(c, x - r, y, x + r, y, 2, col);
        kit::line(c, x, y - r, x, y + r, 2, col);
        kit::line(c, x - r * .55f, y - r * .55f, x + r * .55f, y + r * .55f, 1.4, col, 180);
        kit::line(c, x - r * .55f, y + r * .55f, x + r * .55f, y - r * .55f, 1.4, col, 180);
        disc(c, x, y, 2.5f, col);
    }

    void pill(Canvas& c, const Box& b, Rgb fill_colour, bool pressed, const std::string& key, const std::string& words,
              Rgb ink, bool lit);

    // A key's badge in given colours (the kit's key_badge is accent, which vanishes on an accent pill); its width.
    int badge(Canvas& c, int x, int cy, const std::string& key, Rgb fill_colour, Rgb ink) const {
        const auto& f = font();
        const int w = std::max(24, f.measure(key, 16) + 14);
        c.rounded_rect(x, cy - 12, w, 24, 12, fill_colour);
        kit::text(c, f, x + w / 2, f.centred(16, cy), key, 16, ink, 0);
        return w;
    }

    // A row of hints on the card over the board: badges and words in the card's own colours.
    void card_hints(Canvas& c, int cy, const std::vector<kit::Hint>& hints, Rgb fill_colour, Rgb key_ink, Rgb ink) {
        const auto& f = font();
        int width = 0;
        for (size_t i = 0; i < hints.size(); i++) {
            width += std::max(24, f.measure(hints[i].keys, 16) + 14) + 8 + f.measure(hints[i].text, 16) + (i ? 24 : 0);
        }
        int x = 320 - width / 2;
        for (size_t i = 0; i < hints.size(); i++) {
            if (i) {
                x += 24;
            }
            x += badge(c, x, cy, hints[i].keys, fill_colour, key_ink) + 8;
            x += kit::text(c, f, x, f.centred(16, cy), hints[i].text, 16, ink);
        }
    }
};

// The board's ground, drawn once per look and scale: a soft checkerboard (one square a cell) that shows the grid the
// snake moves on without lines, or the old phone's glass with its unlit dots just visible.
void Snake::ground(Canvas& c) {
    const auto& l = look();
    const Rgb a = l.slot, b = l.dark ? blend(a, l.ink, 5) : blend(a, l.panel, 45);
    const uint64_t key = uint64_t(classic_) | uint64_t(a.px() & 0xFFFFFF) << 1 | uint64_t(b.px() & 0xFFFFFF) << 25 |
                         uint64_t(std::lround(c.scale() * 100)) << 49;
    if (key == board_key_ && board_.pixel_w() == c.pixel_w() && board_.pixel_h() == c.pixel_h()) {
        c.paste(board_, 0, 0);
        return;
    }
    board_key_ = key;
    board_.resize_like(c, c.w(), c.h());
    const double k = c.scale();
    for (int py = 0; py < board_.pixel_h(); py++) {
        const int ly = int(std::floor((py + .5) / k)) - board_y;
        for (int px = 0; px < board_.pixel_w(); px++) {
            const int lx = int(std::floor((px + .5) / k)) - board_x;
            Rgb col;
            if (!classic_) {
                col = ((lx / cell) + (ly / cell)) % 2 ? b : a;
            } else {
                // The glass, a touch darker toward the bottom, its unlit dots just visible.
                const Rgb glass = blend(lcd, Rgb{150, 190, 165}, ly * 18 / board_h);
                col = (lx % 4 == 3 || ly % 4 == 3) ? glass : blend(glass, lcd_ink, 5);
            }
            board_.put_px(px, py, col);
        }
    }
    c.paste(board_, 0, 0);
}

// The normal look's snake: a tube through the cells' centres, the head part way along its last step.
void Snake::body(Canvas& c, float ox, float oy, uint32_t t) {
    const auto& g = game_;
    const size_t n = g.body.size();
    if (n < 2) {
        return;
    }
    const auto& l = look();
    const float cz = float(cell), p = progress(t);
    const float bx = float(board_x) + ox, by = float(board_y) + oy, W = float(board_w), H = float(board_h);
    // The cells' centres along the body, unwrapped so a body across the edge stays in one piece.
    std::vector<std::pair<float, float>> nodes(n);
    nodes[0] = {bx + g.body[0].x * cz + cz / 2, by + g.body[0].y * cz + cz / 2};
    for (size_t k = 1; k < n; k++) {
        const auto [dx, dy] = delta(g.body[k - 1], g.body[k]);
        nodes[k] = {nodes[k - 1].first + dx * cz, nodes[k - 1].second + dy * cz};
    }
    std::vector<std::pair<float, float>> path;
    // The head: from the cell it left toward the one it is going into, and a lunge into whatever ended it.
    const auto [hdx, hdy] = delta(g.body[1], g.body[0]);
    float hx = nodes[1].first + (nodes[0].first - nodes[1].first) * p,
          hy = nodes[1].second + (nodes[0].second - nodes[1].second) * p;
    if (state_ == State::Over && animations()) {
        const float a = float(t - over_at_), lunge = a < 180 ? std::sin(a / 180 * 3.14159f) * .45f : 0;
        const float ddx = g.dir == snake::Dir::Left    ? -1
                          : g.dir == snake::Dir::Right ? 1
                                                       : 0,
                    ddy = g.dir == snake::Dir::Up     ? -1
                          : g.dir == snake::Dir::Down ? 1
                                                      : 0;
        hx += ddx * cz * lunge;
        hy += ddy * cz * lunge;
    }
    path.push_back({hx, hy});
    for (size_t k = 1; k < n; k++) {
        path.push_back(nodes[k]);
    }
    // The tail: still leaving the cell it let go of.
    if (g.tail_moved && g.steps > 0) {
        const auto [tdx, tdy] = delta(g.body[n - 1], g.last_tail);
        const float px = nodes[n - 1].first + tdx * cz, py = nodes[n - 1].second + tdy * cz;
        path.push_back({px + (nodes[n - 1].first - px) * p, py + (nodes[n - 1].second - py) * p});
    }

    // Points every few pixels from head to tail, with the distance from the head.
    struct Stamp {
        float x, y, s;
    };

    std::vector<Stamp> stamps;
    float along = 0, length_px = 0;
    for (size_t i = 0; i + 1 < path.size(); i++) {
        length_px += std::hypot(path[i + 1].first - path[i].first, path[i + 1].second - path[i].second);
    }
    // A stamp every few pixels, fewer on a very long snake, so a frame stays a few hundred discs.
    const float spacing = std::max(4.f, length_px / 400);
    for (size_t i = 0; i + 1 < path.size(); i++) {
        const float sx = path[i].first, sy = path[i].second, ex = path[i + 1].first, ey = path[i + 1].second;
        const float length = std::hypot(ex - sx, ey - sy);
        for (float d = i == 0 ? 0 : spacing - std::fmod(along, spacing); d < length; d += spacing) {
            stamps.push_back({sx + (ex - sx) * d / length, sy + (ey - sy) * d / length, along + d});
        }
        along += length;
    }
    if (!path.empty()) {
        stamps.push_back({path.back().first, path.back().second, along});
    }
    const float total = std::max(1.f, along);
    // The end: the snake bursts from the head down, one piece a moment.
    float gone = -1;
    if (state_ == State::Over && !classic_ && animations()) {
        const int each = std::max(16, 700 / std::max<int>(1, int(n)));
        gone = (float(t - over_at_) - 320) / float(each) * cz;
    }
    const float z = cz / 16, head_r = 6.8f * z, body_r = 6.f * z, tail_r = 2.6f * z;
    const auto radius = [&](float s) {
        // Full along the body, narrowing over the last three cells to a point of a tail.
        const float to_tail = std::clamp((total - s) / std::min(total * .7f, 3 * cz), 0.f, 1.f);
        float rad = tail_r + (body_r - tail_r) * std::sqrt(to_tail);
        rad += (head_r - body_r) * std::max(0.f, 1 - s / cz); // swelling into the head
        // Swallowed food, a bulge travelling down.
        for (int b : g.bulges) {
            const float at = (p + float(b) - 1) * cz;
            if (at >= 0) {
                rad += 3.2f * z * std::max(0.f, 1 - std::abs(s - at) / (.9f * cz));
            }
        }
        return rad;
    };
    const Rgb accent = l.accent, well = l.slot, shade = l.shadow();
    // Drawn twice where it crosses an edge, so it slides off one side and on at the other.
    const auto wrapped = [&](float x0, float y0, float rad, auto&& draw) {
        float x = x0, yy = y0;
        while (x < bx) {
            x += W;
        }
        while (x >= bx + W) {
            x -= W;
        }
        while (yy < by) {
            yy += H;
        }
        while (yy >= by + H) {
            yy -= H;
        }
        for (int i = -1; i <= 1; i++) {
            for (int j = -1; j <= 1; j++) {
                const float px = x + i * W, py = yy + j * H;
                if (px + rad + 4 < bx || px - rad - 4 > bx + W || py + rad + 4 < by || py - rad - 4 > by + H) {
                    continue;
                }
                draw(px, py);
            }
        }
    };
    // The stamps overlap, so the shadow's faint layers add up: soft at its edges, deeper under the middle.
    const int shadow_alpha = l.dark ? 34 : 18;
    for (size_t i = stamps.size(); i-- > 0;) {
        const auto& s = stamps[i];
        if (s.s < gone || (i % 2 && i + 1 != stamps.size())) {
            continue; // the soft shadow needs only every other
        }
        const float rad = radius(s.s);
        wrapped(s.x, s.y, rad, [&](float x, float yy) { disc(c, x + 3, yy + 4.5f, rad, shade, shadow_alpha); });
    }
    for (size_t i = stamps.size(); i-- > 0;) {
        const auto& s = stamps[i];
        if (s.s < gone) {
            continue;
        }
        const float rad = radius(s.s), share = s.s / total;
        // Accent at the head, easing toward the board at the tail.
        const Rgb colour = blend(accent, well, int(38 * share));
        wrapped(s.x, s.y, rad, [&](float x, float yy) { disc(c, x, yy, rad, colour); });
    }
    // The shine along its back: an opaque lighter line (translucent stamps would pile up into beads).
    for (size_t i = stamps.size(); i-- > 0;) {
        const auto& s = stamps[i];
        if (s.s < gone) {
            continue;
        }
        const float rad = radius(s.s);
        const Rgb shine = blend(blend(accent, well, int(38 * s.s / total)), white, 26);
        wrapped(s.x, s.y, rad, [&](float x, float yy) { disc(c, x - rad * .2f, yy - rad * .32f, rad * .36f, shine); });
    }
    if (gone > 0) {
        return; // the head went first
    }
    // The head: a touch wider, eyes that follow the apple and blink, a tongue that flicks.
    const float vx = float(hdx), vy = float(hdy);
    const float fx = bx + g.food.x * cz + cz / 2, fy = by + g.food.y * cz + cz / 2;
    const float near = std::hypot(fx - hx, fy - hy) / cz;
    const bool dead = state_ == State::Over;
    const float hungry = dead ? 0 : smooth(3, 1, near);
    const float hr = head_r + (.8f + hungry * .9f) * z;
    wrapped(hx, hy, hr, [&](float x, float yy) {
        disc(c, x, yy, hr, accent);
        disc(c, x - hr * .2f, yy - hr * .32f, hr * .4f, blend(accent, white, 26));
        const float px = -vy, py = vx;
        // A tongue now and then, and all the time when the apple is close.
        if (!dead && ((t % 2600) < 170 || (hungry > .5f && (t % 520) < 200))) {
            const Rgb tongue{214, 54, 84};
            const float reach = 7 * z;
            const float sx = x + vx * hr, sy = yy + vy * hr, ex = x + vx * (hr + reach), ey = yy + vy * (hr + reach);
            kit::line(c, sx, sy, ex, ey, 2, tongue);
            kit::line(c, ex, ey, ex + vx * 4 * z + px * 3 * z, ey + vy * 4 * z + py * 3 * z, 2, tongue);
            kit::line(c, ex, ey, ex + vx * 4 * z - px * 3 * z, ey + vy * 4 * z - py * 3 * z, 2, tongue);
        }
        for (int side = -1; side <= 1; side += 2) {
            const float ex = x + vx * 2.2f * z + px * 3.6f * z * side, ey = yy + vy * 2.2f * z + py * 3.6f * z * side;
            if (dead) {
                // Crosses for eyes.
                const float e = 2 * z;
                kit::line(c, ex - e, ey - e, ex + e, ey + e, 2, white);
                kit::line(c, ex - e, ey + e, ex + e, ey - e, 2, white);
                continue;
            }
            if ((t % 3400) < 120) {
                c.fill_rect(int(ex - 2.5f * z), int(ey), int(5 * z), 2, white, 220); // a blink
                continue;
            }
            disc(c, ex, ey, 2.7f * z, white);
            const float lx = fx - ex, ly = fy - ey, d = std::max(1.f, std::hypot(lx, ly));
            disc(c, ex + lx / d * 1.1f * z, ey + ly / d * 1.1f * z, 1.5f * z, Rgb{24, 28, 36});
        }
    });
}

// The Classic screen's snake: whole cells, lit a little late and fading out a little late, as an LCD does.
void Snake::body_lcd(Canvas& c, int ox, int oy, uint32_t t) {
    const auto& g = game_;
    const int bx = board_x + ox, by = board_y + oy;
    const int into = state_ == State::Paused ? int(paused_into_) : state_ == State::Over ? 1000 : int(t - step_at_);
    if (state_ == State::Over && t - over_at_ < 900 && ((t - over_at_) / 150) % 2 == 0) {
        return; // it blinks at the end
    }
    // The cell the tail let go of, fading.
    if (g.tail_moved && g.steps > 0 && into < 160) {
        lit(c, bx + g.last_tail.x * cell, by + g.last_tail.y * cell, cell, cell, 255 - into * 255 / 160);
    }
    for (size_t k = 0; k < g.body.size(); k++) {
        const auto cl = g.body[k];
        const int alpha = k == 0 && g.steps > 0 ? std::min(255, 60 + into * 255 / 50) : 255;
        // A swallowed apple shows as a fatter segment; the rest leave a dot of glass at the middle.
        const bool fat = std::find(g.bulges.begin(), g.bulges.end(), int(k)) != g.bulges.end();
        const int x = bx + cl.x * cell, yy = by + cl.y * cell;
        lit(c, x, yy, cell, cell, alpha);
        if (!fat && k > 0 && k % 2 == 0) {
            lcd_ = false;
            c.fill_rect(x + 8, yy + 8, 8, 8, lcd, alpha * 3 / 5);
            lcd_ = true;
        }
    }
    // The head's eye: one dot of glass, toward the way it goes.
    const auto head = g.body.front();
    const int ex = g.dir == snake::Dir::Right ? 16 : 4, ey = g.dir == snake::Dir::Down ? 16 : 4;
    lcd_ = false;
    c.fill_rect(bx + head.x * cell + ex, by + head.y * cell + ey, 4, 4, lcd);
    c.fill_rect(bx + head.x * cell + (snake::vertical(g.dir) ? 16 : ex),
                by + head.y * cell + (snake::vertical(g.dir) ? ey : 16), 4, 4, lcd);
    lcd_ = true;
}

void Snake::board(Canvas& c) {
    const uint32_t t = now();
    const bool classic = classic_;
    const auto& g = game_;
    const auto& l = look();
    ground(c);
    lcd_ = classic;
    // A crash shakes the board for a moment.
    float ox = 0, oy = 0;
    if (state_ == State::Over && t - over_at_ < 360 && animations()) {
        const float a = float(t - over_at_), amp = 7 * (1 - a / 360);
        ox = amp * std::sin(a * .11f);
        oy = amp * std::cos(a * .15f) * .6f;
    }
    const int bx = board_x + int(ox), by = board_y + int(oy);
    const Rgb ink = classic ? lcd_ink : l.ink;
    // The score in the corner, faint, as part of the board; a critter's countdown in the other.
    const int shown = state_ == State::Ready ? 0 : g.score;
    digits(c, padded(shown, 4), 12, board_y + 12, 4, ink, classic ? 150 : 40);
    if (g.bonus_left > 0) {
        digits(c, padded(g.bonus_left, 2), view_w - 12 - 28, board_y + 12, 4, ink, classic ? 150 : 40);
    }
    // Walls: a frame round the board, along the panel's own edges (the outer columns run past them).
    if (g.walls) {
        const int thick = 4;
        if (classic) {
            lit(c, 0, board_y, view_w, thick, 255);
            lit(c, 0, board_y + board_h - thick, view_w, thick, 255);
            lit(c, 0, board_y, thick, board_h, 255);
            lit(c, view_w - thick, board_y, thick, board_h, 255);
        } else {
            const Rgb wall = blend(l.accent, l.slot, 35);
            c.fill_rect(0, board_y, view_w, thick, wall);
            c.fill_rect(0, board_y + board_h - thick, view_w, thick, wall);
            c.fill_rect(0, board_y, thick, board_h, wall);
            c.fill_rect(view_w - thick, board_y, thick, board_h, wall);
        }
    }
    const float p = progress(t);
    const bool eating_now = eaten_step_ == g.steps && g.steps > 0 && p < 1 && state_ != State::Over;
    // The apple: pops in once the last one is gone, and bobs a little.
    {
        const float k = animations() ? pop_in(float(int(t - food_at_)) / 280.f) : 1;
        const float fx = float(bx + g.food.x * cell + cell / 2), fy = float(by + g.food.y * cell + cell / 2);
        if (classic) {
            if (int(t - food_at_) >= 0 || !animations()) {
                for (int row = 0; row < 6; row++) {
                    for (int col = 0; col < 6; col++) {
                        if (lcd_apple[size_t(row)][col] == '#') {
                            lit(c, bx + g.food.x * cell + col * 4, by + g.food.y * cell + row * 4, 4, 4, 255);
                        }
                    }
                }
            }
        } else {
            apple(c, fx, fy + (animations() ? std::sin(float(t % 6283) * .004f) * .8f : 0), k);
        }
    }
    // What the head is about to swallow, shrinking into its mouth (an LCD just switches it off).
    if (eating_now && !classic) {
        const float k = 1 - smooth(.45f, .95f, p);
        const auto at = eaten_cell_;
        if (eaten_bonus_) {
            critter(c, float(bx + at.x * cell + cell), float(by + at.y * cell + cell / 2), eaten_facing_left_, k, 255,
                    t);
        } else {
            apple(c, float(bx + at.x * cell + cell / 2), float(by + at.y * cell + cell / 2), k);
        }
    }
    // The critter, walking from cell to cell; it blinks in its last few steps.
    if (g.bonus_left > 0) {
        const bool walked = g.bonus_moved_step == g.steps;
        const float w = walked ? p : 1;
        const float cx = float(bx) + (g.bonus_from.x + (g.bonus.x - g.bonus_from.x) * w) * cell + cell,
                    cy = float(by) + (g.bonus_from.y + (g.bonus.y - g.bonus_from.y) * w) * cell + cell / 2.f;
        const bool shown_now = g.bonus_left > 10 || (t / 110) % 2 == 0;
        if (classic) {
            if (shown_now) {
                const auto& art = (t / 160) % 2 ? lcd_critter_a : lcd_critter_b;
                const int left = int(cx) - cell, top = int(cy) - cell / 2;
                for (int row = 0; row < 6; row++) {
                    for (int col = 0; col < 12; col++) {
                        if (art[size_t(row)][g.bonus_facing_left ? 11 - col : col] == '#') {
                            lit(c, left + col * 4, top + row * 4, 4, 4, 255);
                        }
                    }
                }
            }
        } else {
            const float k = animations() ? pop_in(float(std::min<uint32_t>(t - step_at_, 400)) / 280.f) : 1;
            critter(c, cx, cy, g.bonus_facing_left, g.bonus_left == snake::bonus_steps ? k : 1, shown_now ? 255 : 90,
                    t);
        }
    }
    // The snake.
    if (classic) {
        body_lcd(c, int(ox), int(oy), t);
    } else {
        body(c, ox, oy, t);
    }
    // Crumbs, and the points floating up from where they were won.
    for (const auto& q : particles_) {
        const float a = float(t - q.born) / 1000.f, life = float(q.life) / 1000.f;
        const float px = q.x + q.vx * a + ox, py = q.y + q.vy * a + 520 * a * a + oy;
        const float fade = 1 - a / life;
        disc(c, px, py, q.size * (cell / 16.f) * (.4f + .6f * fade), q.colour, int(255 * std::min(1.f, fade * 1.6f)));
    }
    for (const auto& q : pops_) {
        const float a = float(t - q.born) / 800.f;
        const int rise = int(26 * smooth(0, 1, a)), alpha = int(255 * (1 - smooth(.55f, 1, a)));
        const std::string text = "+" + std::to_string(q.value);
        const int dot = 4, width = int(text.size()) * 4 * dot - dot;
        const int px = std::clamp(int(q.x) - width / 2, 6, view_w - width - 6);
        const int py = std::max(board_y + 4, int(q.y) - 12 - rise);
        if (!classic) {
            digits(c, text, px + 1, py + 1, dot, l.shadow(), alpha / 3);
        }
        digits(c, text, px, py, dot, classic ? lcd_ink : l.accent, alpha);
    }
    lcd_ = false;
}

// A card over the board when it is not moving: the start, a pause, the end.
void Snake::card(Canvas& c) {
    if (state_ == State::Playing || (state_ == State::Over && !card_shown_)) {
        return;
    }
    const auto& l = look();
    const auto& f = font();
    const bool classic = classic_;
    const int w = 400, h = 148, x = 320 - w / 2, top = board_y + (board_h - h) / 2;
    const Rgb plate = classic ? lcd_ink : Rgb{20, 24, 30}, words = classic ? lcd : white;
    play::soft_round(c, x + 3, top + 5, w, h, 18, l.shadow(), l.dark ? 90 : 40);
    c.rounded_rect(x, top, w, h, 18, plate, classic ? 255 : state_ == State::Ready ? 210 : 232);
    std::string title, note;
    switch (state_) {
    case State::Ready:
        note = tr("Press A or a direction to start");
        break;
    case State::Paused:
        title = asking_ ? tr("End this game?") : tr("Paused");
        note = asking_ ? tr("Score") + " " + std::to_string(game_.score) : tr("Press A to carry on");
        break;
    default:
        title = game_.won ? tr("You win!") : new_best_ ? tr("New best!") : tr("Game over");
        note = tr("Score") + " " + std::to_string(game_.score) + "  ·  " + tr("Best") + " " +
               std::to_string(best_[walls_ ? 1 : 0]);
        break;
    }
    if (state_ == State::Ready) {
        // The name in the dots of the old phones, big, with a little bounce to each letter.
        const int dot = 6, width = 5 * 6 * dot - dot, left = 320 - width / 2;
        const uint32_t t = now();
        const Rgb ink = classic ? lcd : l.accent;
        for (int i = 0; i < 5; i++) {
            const float phase = float(t % 1800) / 1800.f * 6.2832f - float(i) * .55f;
            const int lift = animations() && !still ? int(std::max(0.f, std::sin(phase)) * 5) : 0;
            for (int row = 0; row < 7; row++) {
                for (int col = 0; col < 5; col++) {
                    if (title_glyphs[size_t(i)][size_t(row)][col] == '#') {
                        c.fill_rect(left + i * 6 * dot + col * dot, top + 18 - lift + row * dot, dot - 1, dot - 1, ink);
                    }
                }
            }
        }
    } else {
        const std::string fitted = f.fit(title, 28, w - 40);
        kit::text(c, f, 320, f.centred(28, top + 46), fitted, 28, words, 0);
        if (new_best_ && !classic && state_ == State::Over) {
            sparkle(c, float(320 - f.measure(fitted, 28) / 2 - 22), float(top + 46), 9, l.accent);
        }
    }
    kit::text(c, f, 320, f.centred(16, top + (state_ == State::Ready ? 92 : 88)), f.fit(note, 16, w - 32), 16,
              classic ? lcd : Rgb{214, 220, 228}, 0);
    if (state_ == State::Over || asking_) {
        card_hints(
            c, top + 122,
            {{"A", asking_ ? tr("Start over") : tr("Play again")}, {"B", asking_ ? tr("Keep playing") : tr("Leave")}},
            classic ? lcd : l.accent, classic ? lcd_ink : l.on_accent, classic ? lcd : Rgb{170, 178, 190});
    }
}

void Snake::draw_top(Canvas& c) {
    board(c);
    card(c);
}

// A footer pill: the key's badge and the words, centred.
void Snake::pill(Canvas& c, const Box& b, Rgb fill_colour, bool pressed, const std::string& key,
                 const std::string& words, Rgb ink, bool lit) {
    const auto& f = font();
    play::raised(c, look(), b.x, b.y, b.w, b.h, 14, fill_colour, pressed ? 1 : 0);
    const int sink = pressed ? 2 : 0, cy = b.y + b.h / 2 + sink;
    const std::string fitted = f.fit(words, 20, b.w - 80);
    const int width = 34 + f.measure(fitted, 20), x = b.x + (b.w - width) / 2;
    if (lit) {
        badge(c, x, cy, key, look().on_accent, fill_colour);
    } else {
        kit::key_badge(c, look(), f, x, cy, key);
    }
    kit::text(c, f, x + 34, f.centred(20, cy), fitted, 20, ink);
}

void Snake::draw_bottom(Canvas& c) {
    const auto& l = look();
    const auto& f = font();
    const bool playing = state_ == State::Playing || asking_; // speed and walls locked
    play::backdrop(c, l);
    // The header: back, the name, a rule with the accent's notch.
    play::raised(c, l, 24, 18, 48, 48, 24, button_ == 0 ? l.focus : l.panel, button_ == 0 ? 1 : 0);
    play::icon(c, l, Icon::Back, 48, 42 + (button_ == 0 ? 2 : 0), 22, l.ink);
    kit::text(c, f, 88, f.centred(28, 42), tr("Snake"), 28, l.ink);
    c.fill_rect(24, 77, 592, 1, l.line);
    c.fill_rect(24, 76, 44, 2, l.accent);
    // Score and best, in the dots of the old phones. The score counts what has dropped in from above.
    if (l.material == play::Look::Material::Glass) {
        play::card(c, l, Box{24, card_y, 278, card_h}, true);
        play::card(c, l, Box{320, card_y, 296, card_h});
    } else {
        play::card(c, l, Box{24, card_y, 592, card_h});
        if (l.material == play::Look::Material::Paper) {
            for (int y = card_y + 8; y < card_y + card_h - 6; y += 10) {
                c.fill_rect(310, y, 2, 6, l.line);
            }
        } else {
            c.fill_rect(320, card_y + 16, 1, card_h - 32, l.line);
        }
    }
    for (int side = 0; side < 2; side++) {
        const int x = side ? 344 : 48;
        kit::text(c, f, x, f.centred(16, card_y + 24), tr(side ? "Best" : "Score"), 16, l.muted);
        const int value = side ? best_[walls_ ? 1 : 0] : state_ == State::Ready ? 0 : shown_score_;
        if (!side && score_pulse_) {
            const float a = 1 - float(now() - score_pulse_at_) / 320.f;
            if (a > 0) {
                c.rounded_rect(x - 10, card_y + 34, 4 * 8 * int(std::to_string(value).size()) + 12, 56, 12, l.accent,
                               int(70 * a));
            }
        }
        digits(c, std::to_string(value), x, card_y + 44, 8, side ? l.ink : l.accent);
        if (side && new_best_ && state_ == State::Over) {
            sparkle(c, 590, float(card_y + 26), 9, l.accent);
        }
    }
    if (walls_) {
        const std::string note = f.fit(tr("With walls"), 16, 150);
        kit::text(c, f, 592, f.centred(16, card_y + 24), note, 16, l.muted, 1);
    }
    // Speed: nine steps, as the phone had them. Locked while a game is moving.
    kit::text(c, f, 36, f.centred(16, speeds_y - 18), tr("Speed"), 16, l.muted);
    for (int i = 0; i < snake::levels; i++) {
        const int x = speed_x(i);
        const bool chosen = level_ == i + 1, pressed = button_ == 10 + i;
        const Rgb fill_colour = chosen ? l.accent : pressed ? l.focus : l.panel;
        play::raised(c, l, x, speeds_y, speed_w, speed_h, 12,
                     playing && !chosen ? blend(fill_colour, l.background, 40) : fill_colour, pressed ? 1 : 0);
        const Rgb ink = chosen ? l.on_accent : playing ? l.muted : l.ink;
        kit::text(c, f, x + speed_w / 2, f.centred(24, speeds_y + speed_h / 2 + (pressed ? 2 : 0)),
                  std::to_string(i + 1), 24, ink, 0);
    }
    // Walls and Classic screen: lit while on.
    for (int i = 0; i < 2; i++) {
        const int x = i ? 328 : 24;
        const bool on = i ? classic_ : walls_, pressed = button_ == 20 + i;
        const Rgb fill_colour = on ? l.accent : pressed ? l.focus : l.panel;
        play::raised(c, l, x, switches_y, switch_w, switch_h, 14,
                     playing && i == 0 ? blend(fill_colour, l.background, 40) : fill_colour, pressed ? 1 : 0);
        const int sink = pressed ? 2 : 0, cy = switches_y + switch_h / 2 + sink;
        const Rgb ink = on ? l.on_accent : l.ink;
        // A little picture of each: a framed square for walls, the phone's two greens for the classic display.
        if (i == 0) {
            const Rgb line = on ? l.on_accent : l.accent;
            c.fill_rect(x + 18, cy - 11, 22, 3, line);
            c.fill_rect(x + 18, cy + 8, 22, 3, line);
            c.fill_rect(x + 18, cy - 11, 3, 22, line);
            c.fill_rect(x + 37, cy - 11, 3, 22, line);
            c.fill_rect(x + 26, cy - 3, 6, 6, line);
        } else {
            c.rounded_rect(x + 16, cy - 12, 26, 24, 5, lcd);
            c.fill_rect(x + 21, cy - 2, 12, 4, lcd_ink);
            c.fill_rect(x + 29, cy - 7, 4, 9, lcd_ink);
        }
        const std::string words = tr(i ? "Classic screen" : "Walls");
        const int size = f.measure(words, 20) <= switch_w - 106 ? 20 : 16;
        kit::text(c, f, x + 54, f.centred(size, cy), f.fit(words, size, switch_w - 106), size, ink);
        if (on) {
            badge(c, x + switch_w - 44, cy, i ? "X" : "Y", l.on_accent, l.accent);
        } else {
            kit::key_badge(c, l, f, x + switch_w - 44, cy, i ? "X" : "Y");
        }
    }
    // What the shoulders and the screens do.
    if (state_ == State::Playing) {
        kit::text(c, f, 320, f.centred(16, 396), f.fit(tr("Swipe on either screen to steer"), 16, 580), 16, l.muted, 0);
    } else {
        kit::key_hints(c, l, f, 320, 396, {{"L", tr("Slower")}, {"R", tr("Faster")}}, 0, 16);
    }
    const std::string go_words = asking_                    ? tr("Start over")
                                 : state_ == State::Ready   ? tr("Start")
                                 : state_ == State::Playing ? tr("Pause")
                                 : state_ == State::Paused  ? tr("Resume")
                                                            : tr("Play again");
    pill(c, Box{footer_x[0], footer_y, footer_w, footer_h}, button_ == 1 ? l.focus : l.panel, button_ == 1, "B",
         asking_ ? tr("Keep playing") : tr("Leave"), l.ink, false);
    pill(c, Box{footer_x[1], footer_y, footer_w, footer_h}, l.accent, button_ == 2, "A", go_words, l.on_accent, true);
}

int main(int argc, char** argv) {
    Snake app;
    bool report = false;
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        if (a == "--seed" && i + 1 < argc) {
            app.seed = uint32_t(std::strtoul(argv[++i], nullptr, 10));
        } else if (a == "--still") {
            app.still = true;
        } else if (a == "--autopilot") {
            app.autopilot = true;
        } else if (a == "--report") {
            report = true;
        }
    }
    const int status = kit::run(app, {"Snake", "snake"}, argc, argv);
    if (report) {
        app.report();
    }
    return status;
}
