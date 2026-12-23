// SPDX-License-Identifier: GPL-3.0-or-later
// Puzzle pack for RG DS Core: four puzzle games in one app, each made for the two panels together. The hub shows
// the focused game's picture and its records above and the four games as big cards below; each game resumes where
// it was left (Home, a power cut or SIGTERM included: everything is in state.ini).
//
//   Solitaire (Klondike)   solitaire.hpp   foundations, stock and waste above; the tableau below
//   Sudoku                 sudoku.hpp      the whole grid above; the box you are in, big, and the digit pad below
//   Picture logic          nonogram.hpp    the picture above; a zoomed part of the grid with its clues below
//   Mines                  mines.hpp       the whole field above; a zoomed window below
//
//   puzzles                          the app (rgds-appkit: --frames/--shot/--press/--tap... as the kit documents)
//   puzzles --script "CMDS"          commands on the first step, ';' between them (tests, screenshots):
//                                    open hub|solitaire|sudoku|nonogram|mines, then the game's own (see command())
//   puzzles --seed N                 new games are dealt from N, N+1... (tests)
//   puzzles --dump                   no window: print the saved state of every game from $RGDS_APP_DATA
//   puzzles --self-test              no window: the rules of all four games
//   puzzles --sudoku LEVEL N SEED    no window: N puzzles of a level: given, solution, grade, attempts, ms
//   puzzles --nonograms              no window: every picture as rows of # and .
//   puzzles --mines W H M SEED X Y   no window: a field after its first cell is opened
#include "common.hpp"
#include "mines.hpp"
#include "nonogram.hpp"
#include "solitaire.hpp"
#include "sudoku.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <set>

namespace puzzles {
namespace {

// ---- sounds: short and quiet, made here ------------------------------------------------------------------------

struct Synth {
    std::vector<float> mix;

    explicit Synth(double seconds) : mix(size_t(seconds * double(kit::audio_rate)), 0.f) {}

    void bell(double at, double hz, double level, double length = .5) {
        static const double partials[][3] = {{1, 1, 1.0}, {2.0, .3, 1.8}, {3.0, .12, 3.0}};
        const int rate = kit::audio_rate, start = int(at * rate), n = int(length * rate);
        for (int i = 0; i < n && start + i < int(mix.size()); i++) {
            const double t = double(i) / rate;
            double v = 0;
            for (const auto& p : partials) {
                v += p[1] * std::sin(2 * M_PI * hz * p[0] * t) * std::exp(-t * 6 * p[2]);
            }
            mix[size_t(start + i)] += float(v * level * std::min(1.0, t / .003));
        }
    }

    void noise(double at, double length, double level, double decay, double smooth, uint64_t seed) {
        Rng rng(seed);
        const int rate = kit::audio_rate, start = int(at * rate), n = int(length * rate);
        double lp = 0;
        for (int i = 0; i < n && start + i < int(mix.size()); i++) {
            const double t = double(i) / rate;
            const double white = (rng.below(20001) - 10000) / 10000.0;
            lp += (white - lp) * smooth;
            mix[size_t(start + i)] += float(lp * level * std::exp(-t * decay) * std::min(1.0, t / .002));
        }
    }

    void sweep(double at, double hz0, double hz1, double length, double level) {
        const int rate = kit::audio_rate, start = int(at * rate), n = int(length * rate);
        double phase = 0;
        for (int i = 0; i < n && start + i < int(mix.size()); i++) {
            const double t = double(i) / n;
            phase += 2 * M_PI * (hz0 * std::pow(hz1 / hz0, t)) / rate;
            const double env = std::min(1.0, t * 20) * (1 - t);
            mix[size_t(start + i)] += float(std::sin(phase) * level * env);
        }
    }

    kit::Sound done() {
        for (auto& v : mix) {
            v = float(std::tanh(v * 1.2) * .7);
        }
        kit::Sound s;
        s.samples = std::move(mix);
        s.channels = 1;
        return s;
    }
};

std::vector<kit::Sound> make_sounds() {
    std::vector<kit::Sound> s;
    s.resize(size_t(Sfx::Count));
    {
        Synth a(.03);
        a.sweep(0, 1900, 1300, .03, .25);
        s[size_t(Sfx::Tap)] = a.done();
    }
    {
        Synth a(.08);
        a.noise(0, .07, .5, 60, .35, 3);
        a.sweep(0, 220, 150, .05, .25);
        s[size_t(Sfx::Place)] = a.done();
    }
    {
        Synth a(.05);
        a.noise(0, .05, .35, 70, .6, 5);
        s[size_t(Sfx::Flip)] = a.done();
    }
    {
        Synth a(.32);
        for (int i = 0; i < 7; i++) {
            a.noise(i * .04, .04, .3, 80, .55, uint64_t(9 + i));
        }
        s[size_t(Sfx::Deal)] = a.done();
    }
    {
        Synth a(.025);
        a.sweep(0, 2800, 2600, .025, .12);
        s[size_t(Sfx::Pencil)] = a.done();
    }
    {
        Synth a(.6);
        a.bell(0, 784, .22);
        a.bell(.09, 1175, .2);
        s[size_t(Sfx::Line)] = a.done();
    }
    {
        Synth a(1.2);
        const double notes[] = {523.3, 659.3, 784.0, 1046.5};
        for (int i = 0; i < 4; i++) {
            a.bell(i * .11, notes[i], .22, .8);
        }
        s[size_t(Sfx::Win)] = a.done();
    }
    {
        Synth a(.07);
        a.sweep(0, 1200, 1700, .06, .2);
        s[size_t(Sfx::Flag)] = a.done();
    }
    {
        Synth a(.14);
        a.sweep(0, 420, 900, .12, .22);
        a.noise(0, .08, .15, 40, .2, 11);
        s[size_t(Sfx::Open)] = a.done();
    }
    {
        Synth a(.7);
        a.noise(0, .7, .9, 6, .08, 13);
        a.sweep(0, 90, 38, .5, .5);
        s[size_t(Sfx::Boom)] = a.done();
    }
    {
        Synth a(.1);
        a.sweep(0, 200, 170, .09, .2);
        s[size_t(Sfx::Error)] = a.done();
    }
    return s;
}

// ---- the hub's pictures ---------------------------------------------------------------------------------------

const char* game_name(GameId g) {
    static const char* n[] = {"Solitaire", "Sudoku", "Picture logic", "Mines"};
    return n[int(g)];
}

const char* game_blurb(GameId g) {
    static const char* n[] = {"Klondike: the cards go home above", "Numbers in a grid, one of each",
                              "Fill the grid, find the picture", "Open the field, flag the mines"};
    return n[int(g)];
}

class Puzzles : public Host {
public:
    SolitaireView solitaire{*this};
    SudokuView sudoku{*this};
    NonogramView nonogram{*this};
    MinesView mines{*this};
    std::string script;
    uint64_t seed = 0; // --seed

    View* view(GameId g) {
        switch (g) {
        case GameId::Solitaire:
            return &solitaire;
        case GameId::Sudoku:
            return &sudoku;
        case GameId::Nonogram:
            return &nonogram;
        default:
            return &mines;
        }
    }

    const View* view(GameId g) const { return const_cast<Puzzles*>(this)->view(g); }

    // ---- Host ----------------------------------------------------------------------------------------------
    void sfx(Sfx which, double volume, double pan) override {
        if (!sounds_on_) {
            return;
        }
        if (sounds_.empty()) {
            sounds_ = make_sounds();
        }
        play_sound(sounds_[size_t(which)], volume * .55, pan);
    }

    void go_hub() override {
        if (current_ >= 0) {
            view(GameId(current_))->leave();
        }
        current_ = -1;
        haptic(Haptic::Back);
        save_soon();
        redraw();
    }

    Stats& stats(const std::string& key) override { return stats_[key]; }

    bool sounds_on() const override { return sounds_on_; }

    void set_sounds(bool on) override { sounds_on_ = on; }

    uint64_t new_seed() override {
        if (seed) {
            return seed++;
        }
        const auto t = std::chrono::steady_clock::now().time_since_epoch().count();
        return uint64_t(t) ^ (uint64_t(std::time(nullptr)) << 20) ^ 0x5DEECE66Dull;
    }

    // ---- App -----------------------------------------------------------------------------------------------
    void load(const kit::Store& s) override {
        for (int g = 0; g < game_count; g++) {
            view(GameId(g))->load(s);
        }
        for (const auto& [key, value] : s.values) {
            if (key.rfind("stats.", 0) == 0) {
                stats_[key.substr(6)].load(s, key);
            }
        }
        sounds_on_ = s.integer("sounds", 1) != 0;
        focus_ = int(std::clamp(s.integer("hub.focus", 0), 0L, long(game_count - 1)));
        current_ = int(std::clamp(s.integer("mode", -1), -1L, long(game_count - 1)));
        if (current_ >= 0) {
            focus_ = current_;
        }
    }

    void save(kit::Store& s) const override {
        for (int g = 0; g < game_count; g++) {
            view(GameId(g))->save(s);
        }
        for (const auto& [key, st] : stats_) {
            s.set("stats." + key, st.text());
        }
        s.set("sounds", sounds_on_);
        s.set("hub.focus", focus_);
        s.set("mode", current_);
    }

    void update(const kit::Input& in, double dt) override {
        if (!started_) {
            started_ = true;
            if (current_ >= 0) {
                view(GameId(current_))->enter();
            }
            run_script();
        }
        if (current_ >= 0) {
            view(GameId(current_))->update(in, dt);
            return;
        }
        hub(in, dt);
    }

    void draw_top(Canvas& c) override {
        if (current_ >= 0) {
            return view(GameId(current_))->draw_top(c);
        }
        hub_top(c);
    }

    void draw_bottom(Canvas& c) override {
        if (current_ >= 0) {
            return view(GameId(current_))->draw_bottom(c);
        }
        hub_bottom(c);
    }

    void draw_stage(Canvas& c, Screen s, int top) override {
        if (current_ >= 0) {
            view(GameId(current_))->draw_stage(c, s, top);
        }
    }

    void open(int g) {
        current_ = g;
        focus_ = g;
        haptic(Haptic::Open);
        view(GameId(g))->leave(); // a card kept from the last start: the hub promised a new game
        view(GameId(g))->restart_clock();
        view(GameId(g))->enter();
        save_soon();
        redraw();
    }

    void dump(const kit::Store& s) {
        load(s);
        std::printf("mode=%d focus=%d sounds=%d\n", current_, focus_, sounds_on_ ? 1 : 0);
        for (int g = 0; g < game_count; g++) {
            std::printf("%s\n", view(GameId(g))->dump().c_str());
        }
        for (const auto& [key, st] : stats_) {
            std::printf("stats %s %s\n", key.c_str(), st.text().c_str());
        }
    }

private:
    std::map<std::string, Stats> stats_;
    std::vector<kit::Sound> sounds_;
    bool sounds_on_ = true, started_ = false, show_focus_ = false;
    int current_ = -1, focus_ = 0;
    double press_ = 0;
    int pressed_card_ = -1;

    void run_script() {
        static const char* names[] = {"solitaire", "sudoku", "nonogram", "mines"};
        for (const auto& part : split(script, ';')) {
            std::vector<std::string> w;
            for (const auto& word : split(part, ' ')) {
                if (!word.empty()) {
                    w.push_back(word);
                }
            }
            if (w.empty()) {
                continue;
            }
            if (w[0] == "open" && w.size() > 1) {
                if (w[1] == "hub") {
                    current_ = -1;
                }
                for (int g = 0; g < game_count; g++) {
                    if (w[1] == names[g]) {
                        open(g);
                    }
                }
                continue;
            }
            if (w[0] == "focus" && w.size() > 1) {
                focus_ = std::clamp(std::atoi(w[1].c_str()), 0, game_count - 1);
                continue;
            }
            if (w[0] == "sounds" && w.size() > 1) {
                sounds_on_ = w[1] == "on";
                continue;
            }
            bool done = false;
            for (int g = 0; g < game_count; g++) {
                if (w[0] == names[g]) {
                    if (current_ != g) {
                        open(g);
                    }
                    done = view(GameId(g))->command({w.begin() + 1, w.end()});
                }
            }
            if (!done) {
                std::fprintf(stderr, "puzzles: script: not understood: %s\n", part.c_str());
            }
        }
        save_soon();
        redraw();
    }

    // ---- the hub ---------------------------------------------------------------------------------------------
    Box card_box(int g) const {
        const int x = 16 + g % 2 * 312, y = 16 + g / 2 * 232;
        return world_box({x, y, 296, 216}, {x, y + (g % 2 ? 7 : -7), 296, 216}, {x - 4, y - 4, 304, 224});
    }

    void hub(const kit::Input& in, double dt) {
        if (in.buttons_used) {
            show_focus_ = true;
            int f = focus_;
            if (in.pressed(Button::Left) || in.pressed(Button::Right)) {
                f ^= 1;
            }
            if (in.pressed(Button::Up) || in.pressed(Button::Down)) {
                f ^= 2;
            }
            if (f != focus_) {
                focus_ = f;
                haptic(Haptic::Tick);
                redraw();
            }
            if (in.pressed(Button::A) || in.pressed(Button::Start)) {
                pressed_card_ = focus_;
                press_ = 1;
                return open(focus_);
            }
        }
        const auto& t = in.touch;
        if (t.began) {
            show_focus_ = false;
            pressed_card_ = -1;
            for (int g = 0; g < game_count; g++) {
                if (card_box(g).contains(t.x, t.y)) {
                    pressed_card_ = g;
                    press_ = 1;
                    if (focus_ != g) {
                        focus_ = g, haptic(Haptic::Tick);
                    }
                }
            }
            redraw();
        }
        if (t.tap()) {
            for (int g = 0; g < game_count; g++) {
                if (card_box(g).contains(t.x, t.y)) {
                    return open(g);
                }
            }
        }
        if (t.ended) {
            pressed_card_ = -1, redraw();
        }
        if (press_ > 0 && pressed_card_ < 0) {
            press_ = animations() ? std::max(0.0, press_ - dt * 8) : 0;
            animate();
            redraw(Screen::Bottom);
        }
        (void)dt;
    }

    std::vector<std::pair<std::string, std::string>> records(GameId g) {
        std::vector<std::pair<std::string, std::string>> out;
        auto best = [&](const std::string& key) {
            const Stats& s = stats_[key];
            return s.best > 0 ? clock_text(s.best) : std::string("–");
        };
        auto won = [&](const std::string& key) {
            const Stats& s = stats_[key];
            return std::to_string(s.won) + " / " + std::to_string(s.played);
        };
        switch (g) {
        case GameId::Solitaire:
            out = {{tr("Draw 1 won"), won("sol1")},
                   {tr("Draw 1 best"), best("sol1")},
                   {tr("Draw 3 won"), won("sol3")},
                   {tr("Draw 3 best"), best("sol3")},
                   {tr("Streak"), std::to_string(stats_["sol1"].streak + stats_["sol3"].streak)}};
            break;
        case GameId::Sudoku:
            for (int l = 1; l <= 4; l++) {
                out.push_back({tr(SudokuView::level_name(l)), best("sud" + std::to_string(l))});
            }
            out.push_back({tr("Solved"), std::to_string(stats_["sud1"].won + stats_["sud2"].won + stats_["sud3"].won +
                                                        stats_["sud4"].won)});
            break;
        case GameId::Nonogram:
            out = {{tr("Pictures"), std::to_string(nonogram.solved_count()) + " / " + std::to_string(nono::count())}};
            break;
        default:
            for (int l = 0; l < 3; l++) {
                out.push_back({tr(MinesView::level_name(l)), best("mines" + std::to_string(l))});
            }
            out.push_back({tr("Streak"), std::to_string(stats_["mines0"].streak + stats_["mines1"].streak +
                                                        stats_["mines2"].streak)});
            break;
        }
        return out;
    }

    void picture(Canvas& c, GameId g, const Box& b, bool big);
    void hub_top(Canvas& c);
    void hub_bottom(Canvas& c);
};

// A game's picture in a box: the hub's big one above and the cards' small ones below.
void Puzzles::picture(Canvas& c, GameId g, const Box& b, bool big) {
    const auto& l = look();
    const double k = b.w / 320.0;
    auto X = [&](double v) {
        return int(b.x + v * k);
    };
    auto Y = [&](double v) {
        return int(b.y + v * k);
    };
    switch (g) {
    case GameId::Solitaire: {
        if (!big) { // three cards fanned, big enough to read
            const int cw = int(150 * k), ch = int(210 * k);
            draw_card(c, *this, X(14), Y(70), cw, ch, 0, false, 30);
            draw_card(c, *this, X(84), Y(40), cw, ch, 13 + 12, true, 30);
            draw_card(c, *this, X(154), Y(10), cw, ch, 0, true, 30);
            break;
        }
        // A fanned run going home: the four aces above, a run below.
        const int cw = int(76 * k), ch = int(106 * k);
        for (int f = 0; f < 4; f++) {
            draw_card(c, *this, X(20 + f * 74), Y(14), cw, ch, f * 13 + (f == 1 ? 2 : 0), true, big ? 60 : 30);
        }
        const int run[4] = {13 + 12, 11, 13 * 2 + 10, 13 * 3 + 9};
        for (int i = 0; i < 4; i++) {
            draw_card(c, *this, X(110 + i * 4), Y(140 + i * 34), cw, ch, run[i], true, big ? 60 : 30);
        }
        draw_card(c, *this, X(20), Y(140), cw, ch, 0, false, big ? 60 : 30);
        draw_card(c, *this, X(214), Y(160), cw, ch, 13 * 2 + 4, true, big ? 60 : 30);
        break;
    }
    case GameId::Sudoku: {
        const int cell = int(96 * k);
        const int x0 = X(16), y0 = Y(16);
        c.rounded_rect(x0 - 3, y0 - 3, cell * 3 + 6, cell * 3 + 6, int(10 * k),
                       l.dark ? l.line : play::mix(l.line, l.ink, 60));
        const int digits[9] = {5, 0, 8, 0, 3, 0, 1, 0, 9};
        for (int i = 0; i < 9; i++) {
            const int x = x0 + i % 3 * cell, y = y0 + i / 3 * cell;
            const bool lit = digits[i] == 8;
            const Rgb paper = l.dark ? l.panel : hex(0xFFFDF8);
            c.fill_rect(x + 1, y + 1, cell - 2, cell - 2, lit ? play::mix(paper, l.accent, 150) : paper);
            if (i == 5) {
                c.rounded_rect(x + 3, y + 3, cell - 6, cell - 6, int(8 * k), l.accent);
            }
            if (i == 5) {
                c.rounded_rect(x + 6, y + 6, cell - 12, cell - 12, int(6 * k), paper);
            }
            const int d = digits[i];
            if (d) {
                const int size = big ? 36 : 24;
                kit::text(c, font(), x + cell / 2, font().centred(size, y + cell / 2), std::to_string(d), size,
                          lit ? l.on_accent : (l.dark ? l.ink : hex(0x23262E)), 0);
            } else if (big) {
                for (int n : {2, 4, 6}) {
                    kit::text(c, font(), x + cell * (2 * ((n - 1) % 3) + 1) / 6,
                              font().centred(16, y + cell * (2 * ((n - 1) / 3) + 1) / 6), std::to_string(n), 16,
                              l.muted, 0);
                }
            }
        }
        break;
    }
    case GameId::Nonogram: {
        // The last picture solved in colour, or the heart.
        int pick = 0;
        for (int i = 0; i < nono::count(); i++) {
            if (nonogram.best.size() > size_t(i) && nonogram.best[size_t(i)] > 0 && nono::defs()[size_t(i)].w >= 10) {
                pick = i;
            }
        }
        const auto& d = nono::defs()[size_t(pick)];
        const int cell = int(std::min(268.0 / d.w, 268.0 / d.h) * k);
        const int x0 = b.x + (b.w - cell * d.w) / 2 + int(16 * k), y0 = b.y + (b.h - cell * d.h) / 2 + int(16 * k);
        c.fill_rect(x0, y0, cell * d.w, cell * d.h, l.dark ? play::mix(l.background, l.panel, 160) : hex(0xCDD5DF));
        for (int y = 0; y < d.h; y++) {
            for (int x = 0; x < d.w; x++) {
                if (nono::on(d, x, y)) {
                    c.fill_rect(x0 + x * cell, y0 + y * cell, cell, cell, nono::colour(d, x, y));
                }
            }
        }
        if (big) {
            // Its clues along the sides.
            for (int y = 0; y < d.h; y++) {
                const auto cl = nono::row_clue(d, y);
                std::string s;
                for (int v : cl) {
                    s += (s.empty() ? "" : " ") + std::to_string(v);
                }
                if (cell >= 18) {
                    kit::text(c, font(), x0 - 8, font().centred(16, y0 + y * cell + cell / 2), s, 16, l.muted, 1);
                }
            }
        }
        break;
    }
    default: {
        // A corner of a field: an opened area with its numbers and a flag.
        const char* f[6] = {"##1  ", "#21  ", "#1   ", "11  1", "   1#", "  12F"};
        const int cell = int(52 * k);
        const int x0 = X(20), y0 = Y(16);
        const Rgb paper = l.dark ? play::mix(l.background, l.panel, 120) : hex(0xEDEFF2);
        const Rgb tile = l.dark ? play::mix(l.panel, l.accent, 40) : play::mix(hex(0xD9DEE6), l.accent, 34);
        static const uint32_t ink[3] = {0, 0x2F6FD8, 0x2E9A4E};
        for (int y = 0; y < 6; y++) {
            for (int x = 0; x < 5; x++) {
                const char ch = f[y][x];
                const int px = x0 + x * cell, py = y0 + y * cell;
                if (ch == '#' || ch == 'F') {
                    c.rounded_rect(px + 2, py + 2, cell - 4, cell - 4, int(8 * k), tile);
                    if (ch == 'F') {
                        draw_flag(c, px + cell / 2.0, py + cell / 2.0, cell * .6, l.ink, hex(0xD63B42));
                    }
                } else {
                    c.fill_rect(px + 1, py + 1, cell - 2, cell - 2, paper);
                    if (ch != ' ') {
                        kit::text(c, font(), px + cell / 2, font().centred(big ? 28 : 20, py + cell / 2),
                                  std::string(1, ch), big ? 28 : 20, hex(ink[ch - '0']), 0);
                    }
                }
            }
        }
        break;
    }
    }
}

void Puzzles::hub_top(Canvas& c) {
    const auto& l = look();
    c.fill(l.background);
    header(c, *this, tr("Puzzle pack"));
    const GameId g = GameId(focus_);
    const Box frame{24, 48, 340, 340};
    play::soft_round(c, frame.x, frame.y + 6, frame.w, frame.h, 20, l.shadow(), l.dark ? 110 : 40);
    play::card(c, l, frame, false, 20);
    picture(c, g, {frame.x + 10, frame.y + 10, 320, 320}, true);
    const int rx = 388;
    const std::string title = tr(game_name(g));
    const int title_size = font().measure(title, 28) <= 616 - rx ? 28 : 24;
    kit::text(c, font(), rx, 84, font().fit(title, title_size, 616 - rx), title_size, l.ink);
    // The blurb in up to two lines.
    {
        const std::string blurb = tr(game_blurb(g));
        std::string line, rest = blurb;
        int y = 116;
        while (!rest.empty() && y <= 140) {
            size_t cut = rest.size();
            while (font().measure(rest.substr(0, cut), 16) > 616 - rx) {
                const size_t sp = rest.rfind(' ', cut - 1);
                if (sp == std::string::npos || sp == 0) {
                    break;
                }
                cut = sp;
            }
            kit::text(c, font(), rx, y, font().fit(rest.substr(0, cut), 16, 616 - rx), 16, l.muted);
            rest = cut < rest.size() ? rest.substr(cut + 1) : "";
            y += 22;
        }
    }
    int y = 186;
    for (const auto& [label, value] : records(g)) {
        kit::text(c, font(), rx, y, font().fit(label, 16, 140), 16, l.muted);
        kit::text(c, font(), 616, y, value, 20, l.ink, 1);
        c.fill_rect(rx, y + 10, 616 - rx, 1, l.line, 140);
        y += 34;
    }
    const View* v = view(g);
    if (v->in_progress()) {
        play::chip(c, l, font(), 24, 416, trf("Resume at {0}", {clock_text(v->seconds())}), true);
    }
    kit::key_hints(c, l, font(), 320, 464, {{"A", tr("Play")}, {"LEFT RIGHT", tr("Choose")}}, 0, 16);
}

void Puzzles::hub_bottom(Canvas& c) {
    const auto& l = look();
    play::backdrop(c, l);
    for (int g = 0; g < game_count; g++) {
        const Box b = card_box(g);
        const bool f = g == focus_;
        const double p = g == pressed_card_ ? press_ : 0;
        if (f && show_focus_) {
            c.rounded_rect(b.x - 5, b.y - 5, b.w + 10, b.h + 10, 22, l.accent);
            c.rounded_rect(b.x - 2, b.y - 2, b.w + 4, b.h + 4, 19, l.background);
        }
        play::raised(c, l, b.x, b.y, b.w, b.h, 18, f ? play::mix(l.panel, l.accent, l.dark ? 50 : 34) : l.panel, p);
        const int dy = int(std::lround(3 * p));
        picture(c, GameId(g), {b.x + 14, b.y + 14 + dy, 120, 120}, false);
        const std::string name = tr(game_name(GameId(g)));
        const int name_size = font().measure(name, 24) <= b.w - 160 ? 24 : 20;
        kit::text(c, font(), b.x + 148, b.y + 46 + dy, font().fit(name, name_size, b.w - 156), name_size, l.ink);
        const View* v = view(GameId(g));
        if (v->in_progress()) {
            kit::text(c, font(), b.x + 148, b.y + 80 + dy, font().fit(tr("Resume"), 20, b.w - 156), 20, l.accent);
            kit::text(c, font(), b.x + 148, b.y + 108 + dy, clock_text(v->seconds()), 20, l.muted);
        } else {
            kit::text(c, font(), b.x + 148, b.y + 80 + dy, font().fit(tr("New game"), 20, b.w - 156), 20, l.muted);
        }
        // One record along the card's foot.
        std::string foot;
        if (g == int(GameId::Nonogram)) {
            foot = trf("{0} of {1} pictures", {std::to_string(nonogram.solved_count()), std::to_string(nono::count())});
        } else {
            int won = 0;
            for (const auto& [key, st] : stats_) {
                if ((g == 0 && key.rfind("sol", 0) == 0) || (g == 1 && key.rfind("sud", 0) == 0) ||
                    (g == 3 && key.rfind("mines", 0) == 0)) {
                    won += st.won;
                }
            }
            foot = trf("Won {0}", {std::to_string(won)});
        }
        c.fill_rect(b.x + 14, b.y + 158 + dy, b.w - 28, 1, l.line, 160);
        kit::text(c, font(), b.x + 16, b.y + 190 + dy, font().fit(foot, 20, b.w - 32), 20, l.muted);
        play::touch_target(b);
    }
}

// ---- the self-test ----------------------------------------------------------------------------------------------

int failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) {
        failures++;
    }
}

bool tableau_sane(const sol::Game& g) {
    std::set<int> seen;
    for (int p = 0; p < sol::pile_count; p++) {
        for (int c : g.pile[size_t(p)]) {
            if (!seen.insert(c).second) {
                return false;
            }
        }
    }
    if (seen.size() != 52) {
        return false;
    }
    for (int t = sol::Tab; t < sol::pile_count; t++) {
        for (int i = g.down[size_t(t)] + 1; i < g.size(t); i++) {
            const int a = g.card(t, i - 1), b = g.card(t, i);
            if (sol::red(a) == sol::red(b) || sol::rank(a) != sol::rank(b) + 1) {
                return false;
            }
        }
    }
    for (int f = sol::Found; f < sol::Tab; f++) {
        for (int i = 0; i < g.size(f); i++) {
            if (sol::rank(g.card(f, i)) != i + 1 || sol::suit(g.card(f, i)) != sol::suit(g.card(f, 0))) {
                return false;
            }
        }
    }
    return true;
}

void test_solitaire() {
    sol::Game g;
    g.deal(42, false);
    int tab = 0;
    bool downs = true;
    for (int c = 0; c < 7; c++) {
        tab += g.size(sol::Tab + c), downs &= g.down[size_t(sol::Tab + c)] == c;
    }
    check(tab == 28 && g.size(sol::Stock) == 24 && downs && tableau_sane(g),
          "solitaire: a deal is 28 + 24, one face up per column");
    sol::Game h2;
    h2.deal(42, false);
    check(h2.save() == g.save(), "solitaire: the same seed deals the same game");
    // Building down in alternating colours; kings on empty columns; aces home.
    sol::Game e;
    e.deal(1, false);
    for (auto& p : e.pile) {
        p.clear();
    }
    e.down.fill(0);
    auto C = [](int suit, int rank) {
        return suit * 13 + rank - 1;
    };
    e.pile[sol::Tab] = {C(0, 8)};               // 8 of spades
    e.pile[sol::Tab + 1] = {C(1, 7)};           // 7 of hearts
    e.pile[sol::Tab + 2] = {C(3, 7)};           // 7 of clubs
    e.pile[sol::Tab + 3] = {C(2, 6)};           // 6 of diamonds
    e.pile[sol::Tab + 4] = {C(0, 1), C(1, 13)}; // ace of spades under the king of hearts (face down)
    e.down[sol::Tab + 4] = 1;
    e.pile[sol::Waste] = {C(1, 1)};
    check(e.can_move(sol::Tab + 1, 1, sol::Tab), "solitaire: red 7 on black 8");
    check(!e.can_move(sol::Tab + 2, 1, sol::Tab), "solitaire: black 7 on black 8 refused");
    check(!e.can_move(sol::Tab + 3, 1, sol::Tab), "solitaire: 6 on 8 refused");
    check(e.can_move(sol::Waste, 1, sol::Found), "solitaire: an ace goes to an empty foundation");
    check(!e.can_move(sol::Tab + 3, 1, sol::Found), "solitaire: a 6 cannot start a foundation");
    check(e.best_target(sol::Waste, 1) >= sol::Found && e.best_target(sol::Waste, 1) < sol::Tab,
          "solitaire: a tap sends an ace home");
    e.pile[sol::Tab + 5].clear();
    check(e.can_move(sol::Tab + 4, 1, sol::Tab + 5), "solitaire: a king goes to an empty column");
    check(!e.can_move(sol::Tab + 0, 1, sol::Tab + 5), "solitaire: an 8 cannot go to an empty column");
    e.move(sol::Tab + 4, 1, sol::Tab + 5);
    check(e.down[sol::Tab + 4] == 0 && e.up(sol::Tab + 4) == 1, "solitaire: the card under turns face up");
    e.move(sol::Tab + 1, 1, sol::Tab);
    e.move(sol::Tab + 2, 1, sol::Tab + 5); // black 7... on the king? refused
    check(e.size(sol::Tab + 5) == 1, "solitaire: a 7 on a king refused");
    check(!e.can_move(sol::Tab + 3, 1, sol::Tab), "solitaire: red 6 on red 7 refused");
    check(!e.can_move(sol::Tab, 2, sol::Found), "solitaire: two cards never go home at once");
    // Draw 1 and 3, and the stock turning over.
    sol::Game d;
    d.deal(7, true);
    d.draw();
    check(d.size(sol::Waste) == 3 && d.size(sol::Stock) == 21 && d.fan == 3, "solitaire: Draw 3 turns three");
    while (d.size(sol::Stock)) {
        d.draw();
    }
    const int waste = d.size(sol::Waste);
    d.draw();
    check(d.pass == 2 && d.size(sol::Stock) == waste && d.size(sol::Waste) == 0,
          "solitaire: an empty stock takes the waste back");
    sol::Game one;
    one.deal(7, false);
    one.draw();
    check(one.size(sol::Waste) == 1 && one.size(sol::Stock) == 23, "solitaire: Draw 1 turns one");
    sol::Game copy;
    check(copy.load(d.save()) && copy.save() == d.save(), "solitaire: save and load round trip");
    check(!copy.load("1;2;3"), "solitaire: a broken save is refused");
    // Random legal play keeps every rule.
    bool sane = true;
    Rng rng(99);
    for (int game = 0; game < 200 && sane; game++) {
        sol::Game r;
        r.deal(uint64_t(game) + 1000, game % 2);
        for (int step = 0; step < 300 && sane; step++) {
            if (rng.below(5) == 0) {
                r.draw();
                continue;
            }
            const int src = 1 + rng.below(sol::pile_count - 1), dst = 2 + rng.below(sol::pile_count - 2);
            const int n = std::max(1, rng.below(std::max(1, r.movable(src)) + 1));
            const bool ok = r.can_move(src, n, dst);
            const bool moved = r.move(src, n, dst);
            sane &= ok == moved && tableau_sane(r);
        }
    }
    check(sane, "solitaire: 60000 random tries, every move legal, no card lost or doubled");
    // Auto-complete finishes a game with every card face up.
    sol::Game a;
    a.deal(3, false);
    for (auto& p : a.pile) {
        p.clear();
    }
    a.down.fill(0);
    for (int s = 0; s < 4; s++) {
        for (int r = 13; r >= 1; r--) {
            a.pile[size_t(sol::Tab + s)].push_back(C(s, r));
        }
    }
    // Make the columns legal runs: alternate colours by swapping hearts and clubs in odd places is not needed for
    // auto-complete, which only takes tops.
    check(a.can_auto(), "solitaire: every card face up allows finishing");
    int guard = 0, src, dst;
    while (a.auto_step(src, dst) && guard++ < 100) {
        a.move(src, 1, dst);
    }
    check(a.won(), "solitaire: auto-complete finishes the game");
}

void test_sudoku(bool timing) {
    sud::Grid empty{};
    check(sud::count_solutions(empty, 2) == 2, "sudoku: an empty grid has many answers");
    const char* easy = "530070000600195000098000060800060003400803001700020006060000280000419005000080079";
    sud::Grid g;
    sud::grid_from(easy, g);
    check(sud::count_solutions(g, 2) == 1, "sudoku: a known puzzle has one answer");
    check(sud::grade(g) == 1, "sudoku: a known easy puzzle needs singles only");
    for (int level = 1; level <= 4; level++) {
        double total = 0, worst = 0;
        bool ok = true;
        const int n = timing ? 6 : 3;
        for (int k = 0; k < n; k++) {
            const auto t0 = std::chrono::steady_clock::now();
            const sud::Puzzle p = sud::generate(level, uint64_t(level * 1000 + k));
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            total += ms;
            worst = std::max(worst, ms);
            sud::Grid solved;
            ok &= sud::count_solutions(p.given, 2) == 1 && sud::solve(p.given, solved) && solved == p.solution;
            ok &= sud::grade(p.given) == level;
            for (int i = 0; i < 81; i++) {
                ok &= !p.given[size_t(i)] || p.given[size_t(i)] == p.solution[size_t(i)];
            }
        }
        char buf[160];
        std::snprintf(buf, sizeof buf,
                      "sudoku: level %d puzzles unique and graded right (%.0f ms on average, %.0f worst)", level,
                      total / n, worst);
        check(ok, buf);
    }
}

void test_nonograms() {
    std::set<std::string> names;
    bool sizes = true, solvable = true;
    for (int i = 0; i < nono::count(); i++) {
        const auto& d = nono::defs()[size_t(i)];
        names.insert(d.name);
        sizes &= d.w >= 5 && d.w <= 15 && d.h >= 5 && d.h <= 15 && int(std::strlen(d.cells)) == d.w * d.h;
        const bool ok = nono::line_solvable(d);
        if (!ok) {
            std::printf("     not line-solvable: %s\n", d.name);
        }
        solvable &= ok;
    }
    check(nono::count() >= 30 && int(names.size()) == nono::count(), "nonogram: 30+ pictures, each named once");
    check(sizes, "nonogram: sizes 5x5 to 15x15");
    check(solvable, "nonogram: every picture has one answer, found line by line");
    const auto& d = nono::defs()[10];
    nono::Board b;
    b.reset(d);
    for (int y = 0; y < d.h; y++) {
        for (int x = 0; x < d.w; x++) {
            b.set(x, y, nono::on(d, x, y) ? 1 : 2);
        }
    }
    check(b.solved(d), "nonogram: the answer solves the board");
    b.set(0, 0, b.at(0, 0) == 1 ? 2 : 1);
    check(!b.solved(d), "nonogram: one cell wrong does not");
}

void test_mines() {
    bool safe = true, flood = true, counts = true;
    for (int lv = 0; lv < 3; lv++) {
        for (int s = 1; s <= 150; s++) {
            const auto& L = mine::level(lv);
            mine::Field f;
            f.reset(L.w, L.h, L.mines, uint64_t(s));
            Rng r(uint64_t(s) * 31 + lv);
            const int first = r.below(L.w * L.h);
            const auto opened = f.open(first);
            counts &= int(std::count(f.mine.begin(), f.mine.end(), 1)) == L.mines;
            safe &= !f.lost && f.count(first) == 0 && opened.size() > 1;
            f.around(first, [&](int j) { safe &= !f.mine[size_t(j)]; });
            // The opened set is exactly the empty region and its edge.
            std::vector<char> want(size_t(f.w * f.h), 0);
            std::vector<int> stack{first};
            want[size_t(first)] = 1;
            while (!stack.empty()) {
                const int c = stack.back();
                stack.pop_back();
                if (f.count(c)) {
                    continue;
                }
                f.around(c, [&](int j) {
                    if (!want[size_t(j)] && !f.mine[size_t(j)]) {
                        want[size_t(j)] = 1, stack.push_back(j);
                    }
                });
            }
            for (int i = 0; i < f.w * f.h; i++) {
                flood &= (f.state[size_t(i)] == mine::Open) == bool(want[size_t(i)]);
            }
        }
    }
    check(counts, "mines: every field has its number of mines");
    check(safe, "mines: the first cell is never a mine and always opens an area");
    check(flood, "mines: an opened area is the empty region and its numbered edge");
    // Chording: with the right flags the rest opens; with too few, nothing.
    mine::Field f;
    f.reset(9, 9, 10, 5);
    f.open(40);
    int num = -1;
    for (int i = 0; i < 81 && num < 0; i++) {
        if (f.state[size_t(i)] == mine::Open && f.count(i) > 0) {
            bool hidden = false;
            f.around(i, [&](int j) { hidden |= f.state[size_t(j)] == mine::Hidden && !f.mine[size_t(j)]; });
            if (hidden) {
                num = i;
            }
        }
    }
    if (num >= 0) {
        check(f.chord(num).empty(), "mines: a chord without the flags opens nothing");
        f.around(num, [&](int j) {
            if (f.mine[size_t(j)]) {
                f.state[size_t(j)] = mine::Flag;
            }
        });
        check(!f.chord(num).empty() && !f.lost, "mines: a chord with the right flags opens the rest");
    }
    mine::Field g;
    check(g.from(f.text()) && g.text() == f.text(), "mines: save and load round trip");
    // Opening every safe cell wins.
    mine::Field w;
    w.reset(9, 9, 10, 8);
    w.open(0);
    for (int i = 0; i < 81; i++) {
        if (!w.mine[size_t(i)]) {
            w.open(i);
        }
    }
    check(w.won(), "mines: every safe cell open wins");
}

int self_test(bool timing) {
    test_solitaire();
    test_sudoku(timing);
    test_nonograms();
    test_mines();
    std::printf("%d failed\n", failures);
    return failures ? 1 : 0;
}

} // namespace
} // namespace puzzles

int main(int argc, char** argv) {
    using namespace puzzles;
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        if (a == "--self-test") {
            return self_test(i + 1 < argc && std::string(argv[i + 1]) == "--timing");
        }
        if (a == "--sudoku" && i + 3 < argc) {
            const int level = std::atoi(argv[i + 1]), n = std::atoi(argv[i + 2]);
            const uint64_t seed = std::strtoull(argv[i + 3], nullptr, 10);
            for (int k = 0; k < n; k++) {
                const auto t0 = std::chrono::steady_clock::now();
                const sud::Puzzle p = sud::generate(level, seed + uint64_t(k));
                const double ms =
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                std::printf("%s %s %d %d %.1f\n", sud::grid_text(p.given).c_str(), sud::grid_text(p.solution).c_str(),
                            sud::grade(p.given), p.attempts, ms);
            }
            return 0;
        }
        if (a == "--nonograms") {
            for (const auto& d : nono::defs()) {
                std::printf("%s %d %d ", d.name, d.w, d.h);
                for (int y = 0; y < d.h; y++) {
                    for (int x = 0; x < d.w; x++) {
                        std::putchar(nono::on(d, x, y) ? '#' : '.');
                    }
                    std::putchar(y + 1 < d.h ? '/' : '\n');
                }
            }
            return 0;
        }
        if (a == "--mines" && i + 6 < argc) {
            mine::Field f;
            f.reset(std::atoi(argv[i + 1]), std::atoi(argv[i + 2]), std::atoi(argv[i + 3]),
                    std::strtoull(argv[i + 4], nullptr, 10));
            const int x = std::atoi(argv[i + 5]), y = std::atoi(argv[i + 6]);
            f.open(y * f.w + x);
            for (int r = 0; r < f.h; r++) {
                for (int c = 0; c < f.w; c++) {
                    std::putchar(f.mine[size_t(r * f.w + c)] ? '*' : '.');
                }
                std::putchar(' ');
                for (int c = 0; c < f.w; c++) {
                    std::putchar(f.state[size_t(r * f.w + c)] == mine::Open ? 'o' : '#');
                }
                std::putchar('\n');
            }
            return 0;
        }
    }
    Puzzles app;
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        if (a == "--script" && i + 1 < argc) {
            app.script = argv[++i];
        } else if (a == "--seed" && i + 1 < argc) {
            app.seed = std::strtoull(argv[++i], nullptr, 10);
        } else if (a == "--dump") {
            const char* data = std::getenv("RGDS_APP_DATA");
            kit::Store s;
            if (!data || !s.read((std::filesystem::path(data) / "state.ini").string())) {
                std::printf("no state\n");
                return 1;
            }
            app.dump(s);
            return 0;
        }
    }
    kit::Options options;
    options.title = "Puzzle pack";
    options.id = "puzzles";
    return kit::run(app, options, argc, argv);
}
