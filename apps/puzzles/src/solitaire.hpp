// SPDX-License-Identifier: GPL-3.0-or-later
// Solitaire (Klondike). The top panel is where cards go: the stock and the waste, the four foundations near the
// hinge, the time, the moves and the pass through the stock. The bottom panel is the tableau you drag cards in, with
// the stock and the waste's top card in a strip above it (the RG DS Plus's top panel takes no touch). A card sent
// home flies up across the hinge to its foundation; one from the waste flies down; the win cascade falls from the
// foundations down through the hinge, leaving its trail on both panels.
//
// sol::Game is the rules alone (no drawing), so the self-test in main.cpp can check them.
#pragma once
#include "common.hpp"

#include <array>
#include <string>
#include <vector>

namespace puzzles {

namespace sol {

// A card is 0..51: suit * 13 + rank - 1, suits 0 spades, 1 hearts, 2 diamonds, 3 clubs.
inline int suit(int c) {
    return c / 13;
}

inline int rank(int c) {
    return c % 13 + 1;
}

inline bool red(int c) {
    return suit(c) == 1 || suit(c) == 2;
}

inline const char* rank_text(int r) {
    static const char* t[] = {"", "A", "2", "3", "4", "5", "6", "7", "8", "9", "10", "J", "Q", "K"};
    return t[std::clamp(r, 0, 13)];
}

// Piles: the stock, the waste, four foundations, seven tableau columns.
constexpr int Stock = 0, Waste = 1, Found = 2, Tab = 6, pile_count = 13;

inline bool is_found(int p) {
    return p >= Found && p < Tab;
}

inline bool is_tab(int p) {
    return p >= Tab && p < pile_count;
}

struct Game {
    std::array<std::vector<int>, pile_count> pile;
    std::array<int, pile_count> down{}; // face-down cards at the foot of a tableau column
    bool three = false;                 // Draw 3
    int pass = 1;                       // the pass through the stock (1 the first)
    int moves = 0;
    int fan = 0; // waste cards shown spread (the last draw's, fewer as they are played)
    uint64_t seed = 0;

    void deal(uint64_t s, bool draw_three) {
        seed = s;
        three = draw_three;
        pass = 1;
        moves = 0;
        fan = 0;
        for (auto& p : pile) {
            p.clear();
        }
        down.fill(0);
        std::vector<int> deck(52);
        for (int i = 0; i < 52; i++) {
            deck[size_t(i)] = i;
        }
        Rng rng(s);
        rng.shuffle(deck);
        size_t at = 0;
        for (int col = 0; col < 7; col++) {
            for (int k = 0; k <= col; k++) {
                pile[size_t(Tab + col)].push_back(deck[at++]);
            }
            down[size_t(Tab + col)] = col;
        }
        while (at < deck.size()) {
            pile[Stock].push_back(deck[at++]);
        }
    }

    int size(int p) const { return int(pile[size_t(p)].size()); }

    int top(int p) const { return pile[size_t(p)].empty() ? -1 : pile[size_t(p)].back(); }

    int card(int p, int i) const { return pile[size_t(p)][size_t(i)]; }

    // Face-up cards on a tableau column (on the others: all of the waste and foundations, none of the stock).
    int up(int p) const { return p == Stock ? 0 : size(p) - down[size_t(p)]; }

    // How many cards can be lifted from the top of a pile.
    int movable(int p) const {
        if (is_tab(p)) {
            return up(p);
        }
        if (p == Waste || is_found(p)) {
            return size(p) ? 1 : 0;
        }
        return 0;
    }

    // Can `c` go on top of `dst` (as one card, or the head of a run on the tableau)?
    bool fits(int c, int dst) const {
        if (is_found(dst)) {
            if (pile[size_t(dst)].empty()) {
                return rank(c) == 1;
            }
            const int t = top(dst);
            return suit(t) == suit(c) && rank(c) == rank(t) + 1;
        }
        if (is_tab(dst)) {
            if (pile[size_t(dst)].empty()) {
                return rank(c) == 13;
            }
            const int t = top(dst);
            return red(t) != red(c) && rank(c) + 1 == rank(t);
        }
        return false;
    }

    bool can_move(int src, int count, int dst) const {
        if (src == dst || count < 1 || count > movable(src)) {
            return false;
        }
        if (!is_found(dst) && !is_tab(dst)) {
            return false;
        }
        if (is_found(dst) && count != 1) {
            return false;
        }
        return fits(card(src, size(src) - count), dst);
    }

    // Moves the top `count` cards; a tableau card left face down on top turns over. False when not allowed.
    bool move(int src, int count, int dst) {
        if (!can_move(src, count, dst)) {
            return false;
        }
        auto& from = pile[size_t(src)];
        auto& to = pile[size_t(dst)];
        to.insert(to.end(), from.end() - count, from.end());
        from.resize(from.size() - size_t(count));
        if (is_tab(src) && down[size_t(src)] > 0 && down[size_t(src)] >= size(src)) {
            down[size_t(src)] = size(src) - 1;
        }
        if (src == Waste) {
            fan = std::min(std::max(fan - 1, size(Waste) ? 1 : 0), size(Waste));
        }
        moves++;
        return true;
    }

    // The stock: one card (or three) onto the waste; an empty stock takes the waste back. False when both are empty.
    bool draw() {
        if (!pile[Stock].empty()) {
            const int n = std::min(three ? 3 : 1, size(Stock));
            for (int i = 0; i < n; i++) {
                pile[Waste].push_back(pile[Stock].back());
                pile[Stock].pop_back();
            }
            fan = three ? n : 1;
            moves++;
            return true;
        }
        if (pile[Waste].empty()) {
            return false;
        }
        pile[Stock].assign(pile[Waste].rbegin(), pile[Waste].rend());
        pile[Waste].clear();
        fan = 0;
        pass++;
        moves++;
        return true;
    }

    // The best place for the top `count` cards of `src` (a tap): home first for a single card, then a column that
    // builds, then an empty column for a king that is not already alone on one. -1 when there is none.
    int best_target(int src, int count) const {
        if (count < 1 || count > movable(src)) {
            return -1;
        }
        if (count == 1 && !is_found(src)) {
            const int c = top(src);
            for (int f = Found; f < Tab; f++) {
                if (!pile[size_t(f)].empty() && can_move(src, 1, f)) {
                    return f;
                }
            }
            for (int f = Found; f < Tab; f++) {
                if (can_move(src, 1, f)) {
                    return f;
                }
            }
            (void)c;
        }
        const int start = is_tab(src) ? src - Tab + 1 : 0;
        for (int k = 0; k < 7; k++) {
            const int t = Tab + (start + k) % 7;
            if (!pile[size_t(t)].empty() && can_move(src, count, t)) {
                return t;
            }
        }
        const bool whole_column = is_tab(src) && count == size(src);
        if (!whole_column) {
            for (int k = 0; k < 7; k++) {
                const int t = Tab + (start + k) % 7;
                if (pile[size_t(t)].empty() && can_move(src, count, t)) {
                    return t;
                }
            }
        }
        return -1;
    }

    bool won() const {
        for (int f = Found; f < Tab; f++) {
            if (size(f) != 13) {
                return false;
            }
        }
        return true;
    }

    bool started() const { return moves > 0; }

    // No cards at all: never dealt (or a save that did not load).
    bool empty() const {
        return std::all_of(pile.begin(), pile.end(), [](const std::vector<int>& p) { return p.empty(); });
    }

    // Every card face up with the stock and waste used up: the rest can go home by itself.
    bool can_auto() const {
        if (!pile[Stock].empty() || !pile[Waste].empty() || won()) {
            return false;
        }
        for (int t = Tab; t < pile_count; t++) {
            if (down[size_t(t)]) {
                return false;
            }
        }
        return true;
    }

    // The next card auto-complete sends home: the lowest rank that fits. False when none does.
    bool auto_step(int& src, int& dst) const {
        int best = 99;
        for (int p = Waste; p < pile_count; p++) {
            if (is_found(p) || pile[size_t(p)].empty()) {
                continue;
            }
            const int c = top(p);
            for (int f = Found; f < Tab; f++) {
                if (can_move(p, 1, f) && rank(c) < best) {
                    best = rank(c), src = p, dst = f;
                }
            }
        }
        return best < 99;
    }

    // One line: version, seed, draw, pass, moves, fan, then each pile as "down:cards" (a character a card).
    static char code(int c) {
        static const char* a = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnop";
        return a[c];
    }

    static int uncode(char ch) {
        if (ch >= '0' && ch <= '9') {
            return ch - '0';
        }
        if (ch >= 'A' && ch <= 'Z') {
            return ch - 'A' + 10;
        }
        if (ch >= 'a' && ch <= 'p') {
            return ch - 'a' + 36;
        }
        return -1;
    }

    std::string save() const {
        std::string s = "1;" + std::to_string(seed) + ";" + (three ? "3" : "1") + ";" + std::to_string(pass) + ";" +
                        std::to_string(moves) + ";" + std::to_string(fan);
        for (int p = 0; p < pile_count; p++) {
            s += ";" + std::to_string(down[size_t(p)]) + ":";
            for (int c : pile[size_t(p)]) {
                s += code(c);
            }
        }
        return s;
    }

    bool load(const std::string& s) {
        const auto f = split(s, ';');
        if (f.size() != size_t(6 + pile_count) || f[0] != "1") {
            return false;
        }
        Game g;
        g.seed = std::strtoull(f[1].c_str(), nullptr, 10);
        g.three = f[2] == "3";
        g.pass = std::max(1, std::atoi(f[3].c_str()));
        g.moves = std::max(0, std::atoi(f[4].c_str()));
        g.fan = std::max(0, std::atoi(f[5].c_str()));
        int seen[52] = {};
        for (int p = 0; p < pile_count; p++) {
            const std::string& v = f[size_t(6 + p)];
            const size_t colon = v.find(':');
            if (colon == std::string::npos) {
                return false;
            }
            g.down[size_t(p)] = std::atoi(v.substr(0, colon).c_str());
            for (size_t i = colon + 1; i < v.size(); i++) {
                const int c = uncode(v[i]);
                if (c < 0 || seen[c]++) {
                    return false;
                }
                g.pile[size_t(p)].push_back(c);
            }
            if (g.down[size_t(p)] < 0 || g.down[size_t(p)] > g.size(p)) {
                return false;
            }
        }
        for (int c = 0; c < 52; c++) {
            if (seen[c] != 1) {
                return false;
            }
        }
        *this = g;
        return true;
    }
};

} // namespace sol

// ---------------------------------------------------------------------------------------------------------------
// Drawing a card, shared by the hub's picture.

struct CardInk {
    Rgb face, edge, red, black, back, back_line, slot;
};

inline CardInk card_ink(const play::Look& l) {
    CardInk k;
    k.face = l.dark ? hex(0xECE8DF) : hex(0xFFFDF8);
    k.edge = l.dark ? hex(0x0B0F16) : hex(0xC9C3B6);
    k.red = hex(0xD63B42);
    k.black = hex(0x23262E);
    k.back = l.accent;
    k.back_line = play::mix(l.accent, Rgb{255, 255, 255}, 90);
    k.slot = l.line;
    return k;
}

inline void draw_card(Canvas& c, const Host& h, int x, int y, int w, int ht, int card, bool face_up,
                      int alpha_shadow = 60) {
    const auto& l = h.look();
    const CardInk k = card_ink(l);
    const int r = std::max(5, w / 10);
    if (alpha_shadow) {
        play::soft_round(c, x, y + 2, w, ht, r, l.shadow(), l.dark ? alpha_shadow * 2 : alpha_shadow);
    }
    c.rounded_rect(x, y, w, ht, r, k.edge);
    if (!face_up) {
        c.rounded_rect(x + 1, y + 1, w - 2, ht - 2, r - 1, Rgb{255, 255, 255});
        c.rounded_rect(x + 3, y + 3, w - 6, ht - 6, r - 2, k.back);
        // A lattice of diamonds, clipped inside the border.
        const int ix = x + 7, iy = y + 7, iw = w - 14, ih = ht - 14;
        c.rounded_rect(ix, iy, iw, ih, std::max(2, r - 4), play::mix(k.back, Rgb{0, 0, 0}, 30));
        const int step = std::max(8, w / 6);
        for (int yy = iy + step / 2; yy < iy + ih; yy += step) {
            for (int xx = ix + step / 2 + ((yy - iy) / step % 2) * step / 2; xx < ix + iw; xx += step) {
                const double s = step * .34;
                fill_poly(c, {{xx, yy - s}, {xx + s, double(yy)}, {xx, yy + s}, {xx - s, double(yy)}}, k.back_line,
                          110);
            }
        }
        return;
    }
    c.rounded_rect(x + 1, y + 1, w - 2, ht - 2, r - 1, k.face);
    const int s = sol::suit(card), rk = sol::rank(card);
    const Rgb ink = sol::red(card) ? k.red : k.black;
    const int size = w >= 80 ? 24 : w >= 60 ? 20 : 16;
    const std::string rt = sol::rank_text(rk);
    const int base = y + 6 + h.font().ascent(size);
    kit::text(c, h.font(), x + 6, base, rt, size, ink);
    const double small = size * .62;
    if (ht >= 90) {
        draw_suit(c, s, x + 6 + h.font().measure(rt, size) / 2.0, base + 6 + small / 2, small, ink);
    } else {
        draw_suit(c, s, x + w - 6 - small / 2, y + 6 + small / 2 + 2, small, ink);
    }
    const double cx = x + w / 2.0, cy = y + ht * .6;
    if (ht < 90) {
        draw_suit(c, s, cx + w * .12, y + ht * .68, ht * .34, ink);
        return;
    }
    if (rk > 10) {
        // A court card: a tinted frame with the letter big and the suit under it.
        const Rgb tint = play::mix(k.face, ink, 26);
        c.rounded_rect(int(x + w * .26), int(y + ht * .3), int(w * .62), int(ht * .62), 6, tint);
        kit::text(c, h.font(), int(cx + w * .07), int(y + ht * .64), rt, 36, ink, 0);
        draw_suit(c, s, cx + w * .07, y + ht * .8, ht * .14, ink);
    } else {
        draw_suit(c, s, cx + w * .06, cy, rk == 1 ? ht * .42 : ht * .32, ink);
    }
}

inline void draw_slot(Canvas& c, const Host& h, int x, int y, int w, int ht, const std::string& mark) {
    const auto& l = h.look();
    const int r = std::max(5, w / 10);
    c.rounded_rect(x, y, w, ht, r, l.line, 200);
    c.rounded_rect(x + 2, y + 2, w - 4, ht - 4, r - 2, l.dark ? play::mix(l.background, l.panel, 128) : l.panel);
    if (!mark.empty()) {
        kit::text(c, h.font(), x + w / 2, h.font().centred(w >= 80 ? 36 : 24, y + ht / 2), mark, w >= 80 ? 36 : 24,
                  l.line, 0);
    }
}

// ---------------------------------------------------------------------------------------------------------------

class SolitaireView : public View {
public:
    explicit SolitaireView(Host& host) : View(host) {}

    sol::Game g;
    bool next_three = false; // the Draw choice for the next deal

    // ---- layout ----------------------------------------------------------------------------------------------
    static constexpr int TW = 92, TH = 128; // cards on the top panel
    static constexpr int CW = 84, CH = 116; // on the tableau
    static constexpr int tab_x = 8, tab_pitch = 90, tab_y = 84;
    static constexpr int waste_fan = 30;

    static Box stock_box() { return {24, 60, TW, TH}; }

    Box waste_box(int i = -1) const { // the i-th fanned card (-1 the top)
        const int n = fanned();
        if (i < 0) {
            i = std::max(0, n - 1);
        }
        return {132 + i * waste_fan, 60, TW, TH};
    }

    static Box found_box(int f) { return {106 + f * 112, 300, TW, TH}; }

    // The strip over the tableau.
    static Box mini_stock() { return {16, 6, 50, 68}; }

    static Box mini_waste() { return {74, 6, 50, 68}; }

    static Box auto_button() { return {290, 12, 128, 56}; }

    static Box undo_button() { return {494, 12, 62, 56}; }

    static Box menu_button() { return {562, 12, 62, 56}; }

    int fanned() const { return std::min(g.size(sol::Waste), g.three ? std::max(1, g.fan) : 1); }

    // Card positions in a tableau column (y of each), squeezed so the column fits above the panel's foot.
    std::vector<int> column_ys(int p, int extra = 0) const {
        const int n = g.size(p) + extra, down = std::min(g.down[size_t(p)], n);
        std::vector<int> ys;
        const int room = 474 - tab_y - CH;
        int dd = 12, uu = 30;
        const int ups = std::max(0, n - down - 1);
        if (down * dd + ups * uu > room) {
            uu = ups ? std::max(14, (room - down * dd) / ups) : uu;
            if (down * dd + ups * uu > room) {
                dd = std::max(4, (room - ups * uu) / std::max(1, down));
            }
        }
        int y = tab_y;
        for (int i = 0; i < n; i++) {
            ys.push_back(y);
            y += i < down ? dd : uu;
        }
        return ys;
    }

    static int column_x(int col) { return tab_x + col * tab_pitch; }

    // Where the i-th card of a pile is drawn, and on which panel.
    Box card_box(int p, int i, Screen& s) const {
        if (sol::is_tab(p)) {
            s = Screen::Bottom;
            const auto ys = column_ys(p, std::max(0, i + 1 - g.size(p)));
            const int y = i < int(ys.size()) ? ys[size_t(i)] : tab_y;
            return {column_x(p - sol::Tab), y, CW, CH};
        }
        s = Screen::Top;
        if (p == sol::Stock) {
            return stock_box();
        }
        if (p == sol::Waste) {
            return waste_box();
        }
        return found_box(p - sol::Found);
    }

    // ---- the view --------------------------------------------------------------------------------------------
    void enter() override {
        if (g.empty() || (g.won() && !restore_result_)) {
            new_game(false);
        }
        h.redraw();
    }

    void leave() override {
        menu_.open = false;
        result_ = Result{};
        restore_result_ = cascading_ = false;
        held_ = -1;
    }

    bool in_progress() const override { return g.started() && !g.won() && !result_.shown; }

    double seconds() const override { return elapsed_; }

    void new_game(bool record_old = true) {
        if (record_old && in_progress()) {
            h.stats(stats_key()).record(false, 0);
        }
        g.deal(h.new_seed(), next_three);
        undo_.clear();
        elapsed_ = 0;
        result_ = Result{};
        cascade_.clear();
        cascading_ = auto_running_ = restore_result_ = false;
        trail_top_ = Canvas();
        trail_bottom_ = Canvas();
        held_ = -1;
        hidden_.fill(0);
        cur_ = sol::Tab;
        depth_ = 0;
        h.sfx(Sfx::Deal);
        h.haptic(kit::App::Haptic::Launch);
        h.save_soon();
        h.redraw();
    }

    std::string stats_key() const { return g.three ? "sol3" : "sol1"; }

    void load(const kit::Store& s) override {
        if (!g.load(s.get("sol.game"))) {
            g = sol::Game{};
        }
        next_three = s.integer("sol.next3", 0) != 0;
        elapsed_ = s.number("sol.time", 0);
        undo_ = s.list("sol.undo");
        restore_result_ = g.won() && s.integer("sol.result", 0); // shown on the first step (no kit calls here)
    }

    void save(kit::Store& s) const override {
        s.set("sol.game", g.save());
        s.set("sol.next3", next_three);
        s.set("sol.time", elapsed_);
        std::vector<std::string> u(undo_.end() - long(std::min<size_t>(undo_.size(), 60)), undo_.end());
        s.set_list("sol.undo", u);
        s.set("sol.result", result_.shown || cascading_ || restore_result_);
    }

    void update(const kit::Input& in, double dt) override {
        const double played = play_clock_.step(h.now());
        if (restore_result_) {
            restore_result_ = false;
            show_result(false);
        }
        if (cascading_) {
            step_cascade(in, dt);
            return;
        }
        if (result_.shown) {
            if (appear_ < 1) {
                appear_ = h.animations() ? std::min(1.0, appear_ + dt * 4) : 1;
                h.animate();
                h.redraw();
            }
            const int r = result_.update(h, in);
            if (r == 1) {
                new_game(false);
            }
            if (r == 2) {
                h.go_hub();
            }
            return;
        }
        if (menu_.open) {
            const std::string id = menu_.update(h, in);
            if (id == "choice") {
                next_three = menu_.item("draw")->choice == 1;
                h.set_sounds(menu_.item("sounds")->choice == 0);
                h.save_soon();
            } else if (id == "new") {
                if (in_progress()) {
                    menu_.ask_new(h);
                } else {
                    new_game();
                }
            } else if (id == "drop") {
                new_game();
            } else if (id == "games") {
                h.go_hub();
            }
            if (!id.empty()) {
                h.redraw();
            }
            return;
        }
        tick(played);
        if (in.pressed(Button::Start)) {
            return open_menu();
        }
        buttons(in);
        touch(in);
        top_touch(in);
        if (press_ > 0) {
            press_ = h.animations() ? std::max(0.0, press_ - dt * 8) : 0;
            h.animate();
            h.redraw(Screen::Bottom);
        }
        if (auto_running_ && !h.flying()) {
            auto_next();
        }
    }

    double ease_appear() const { return kit::ease_out(appear_); }

    void open_menu() {
        menu_.show({{"continue", h.tr("Continue")},
                    {"new", h.tr("New game")},
                    {"draw", h.tr("Draw"), {h.tr("One card"), h.tr("Three cards")}, next_three ? 1 : 0},
                    {"sounds", h.tr("Sounds"), {h.tr("On"), h.tr("Off")}, h.sounds_on() ? 0 : 1},
                    {"games", h.tr("All games")}},
                   h.tr("Solitaire"));
        h.haptic(kit::App::Haptic::Open);
        h.redraw();
    }

    void draw_top(Canvas& c) override;
    void draw_bottom(Canvas& c) override;

    bool command(const std::vector<std::string>& w) override {
        if (w.empty()) {
            return false;
        }
        if (w[0] == "new") {
            if (w.size() > 1) {
                next_three = w[1] == "3";
            }
            new_game(false);
            return true;
        }
        if (w[0] == "draw") {
            return draw_stock(), true;
        }
        if (w[0] == "menu") {
            return open_menu(), true;
        }
        if (w[0] == "tap" && w.size() > 2) { // tap PILE DEPTH: the best place, as a tap does
            tap_card(std::atoi(w[1].c_str()), std::atoi(w[2].c_str()) + 1, Screen::Bottom);
            return true;
        }
        if (w[0] == "move" && w.size() > 3) {
            const int src = std::atoi(w[1].c_str()), n = std::atoi(w[2].c_str()), dst = std::atoi(w[3].c_str());
            return do_move(src, n, dst, false);
        }
        if (w[0] == "finish") { // everything home but the four kings, as if played (screenshots, tests)
            for (int f = 0; f < 4; f++) {
                g.pile[size_t(sol::Found + f)].clear();
                for (int r = 0; r < 12; r++) {
                    g.pile[size_t(sol::Found + f)].push_back(f * 13 + r);
                }
            }
            for (int p = 0; p < sol::pile_count; p++) {
                if (!sol::is_found(p)) {
                    g.pile[size_t(p)].clear(), g.down[size_t(p)] = 0;
                }
            }
            for (int f = 0; f < 4; f++) {
                g.pile[size_t(sol::Tab + f)].push_back(f * 13 + 12);
            }
            g.moves = std::max(g.moves, 1);
            h.redraw();
            return true;
        }
        if (w[0] == "auto") {
            return start_auto(), true;
        }
        if (w[0] == "undo") {
            return undo(), true;
        }
        return false;
    }

    std::string dump() const override {
        // tops=: where each column's top card is drawn on the lower panel (x,y), for tests that tap it.
        std::string tops;
        for (int col = 0; col < 7; col++) {
            const auto ys = column_ys(sol::Tab + col);
            tops +=
                (col ? ";" : "") + std::to_string(column_x(col)) + "," + std::to_string(ys.empty() ? tab_y : ys.back());
        }
        return "solitaire " + g.save() + " time=" + std::to_string(int(elapsed_)) +
               " undo=" + std::to_string(undo_.size()) + " won=" + (g.won() ? "1" : "0") +
               " result=" + (result_.shown ? "1" : "0") + " tops=" + tops;
    }

private:
    double elapsed_ = 0;
    std::vector<std::string> undo_;
    std::array<int, sol::pile_count> hidden_{}; // cards in the air on their way to a pile (not drawn there yet)
    Menu menu_;
    Result result_;
    double appear_ = 1, press_ = 0;
    int press_button_ = -1;
    // The pad: a cursor on a pile (and how deep into a column's face-up cards), and a held pile.
    int cur_ = sol::Tab, depth_ = 0, held_ = -1, held_count_ = 0;
    bool show_focus_ = false;
    // Touch: a drag of cards from a pile.
    int drag_src_ = -1, drag_count_ = 0, drag_dx_ = 0, drag_dy_ = 0, drag_x_ = 0, drag_y_ = 0;
    bool dragging_ = false;
    uint32_t last_tap_ms_ = 0;
    int last_tap_x_ = -100, last_tap_y_ = -100;
    bool auto_running_ = false, restore_result_ = false;

    // The win cascade.
    struct Falling {
        int card;
        double x, y, vx, vy; // stage coordinates
    };

    std::vector<Falling> cascade_;
    bool cascading_ = false;
    double cascade_t_ = 0, launch_t_ = 0;
    int launched_ = 0;
    Canvas trail_top_, trail_bottom_;

    void tick(double played) {
        if (!g.started() || g.won()) {
            return;
        }
        const int before = int(elapsed_);
        elapsed_ += played;
        if (int(elapsed_) != before) {
            h.redraw(Screen::Top);
        }
        h.wake_in(1000 - int(std::fmod(elapsed_, 1.0) * 1000) + 5);
    }

    void snapshot() { undo_.push_back(g.save()); }

    void undo() {
        if (h.flying() || undo_.empty()) {
            h.haptic(kit::App::Haptic::Edge);
            return;
        }
        g.load(undo_.back());
        undo_.pop_back();
        held_ = -1;
        auto_running_ = false;
        h.haptic(kit::App::Haptic::Back);
        h.sfx(Sfx::Flip, .6);
        h.save_soon();
        h.redraw();
    }

    void draw_stock() {
        if (g.size(sol::Stock) == 0 && g.size(sol::Waste) == 0) {
            h.haptic(kit::App::Haptic::Edge);
            return;
        }
        snapshot();
        const bool recycled = g.size(sol::Stock) == 0;
        g.draw();
        h.sfx(recycled ? Sfx::Deal : Sfx::Flip, .8, -.4);
        h.haptic(recycled ? kit::App::Haptic::Select : kit::App::Haptic::Tick);
        h.save_soon();
        h.redraw();
    }

    // A move that flies: the cards leave `from` on panel `fs` and land on their place on the destination.
    bool do_move(int src, int count, int dst, bool fly_it, Box from = {}, Screen fs = Screen::Bottom) {
        if (!g.can_move(src, count, dst)) {
            h.haptic(kit::App::Haptic::Error);
            h.sfx(Sfx::Error, .5);
            return false;
        }
        snapshot();
        std::vector<int> cards(g.pile[size_t(src)].end() - count, g.pile[size_t(src)].end());
        g.move(src, count, dst);
        held_ = -1;
        if (fly_it && h.animations()) {
            Screen ts;
            const Box to = card_box(dst, g.size(dst) - count, ts);
            hidden_[size_t(dst)] += count;
            kit::Flight f;
            f.from_screen = fs;
            f.from = from;
            f.to_screen = ts;
            f.to = to;
            f.arc = fs != ts ? (sol::is_found(dst) ? -30 : 30) : 16;
            f.seconds = fs != ts ? .36 : .24;
            constexpr int gap = 30;
            f.draw = [this, cards](Canvas& c, const Box& at, double) {
                for (size_t i = 0; i < cards.size(); i++) {
                    draw_card(c, h, at.x, at.y + int(i) * gap * at.h / CH, at.w, at.h, cards[i], true, 90);
                }
            };
            f.landed = [this, dst, count] {
                hidden_[size_t(dst)] = std::max(0, hidden_[size_t(dst)] - count);
                h.sfx(Sfx::Place, .7, 0);
                h.haptic(kit::App::Haptic::Tick);
                h.redraw();
                after_move();
            };
            h.fly(f);
        } else {
            h.sfx(Sfx::Place, .7);
            h.haptic(kit::App::Haptic::Tick);
            after_move();
        }
        h.save_soon();
        h.redraw();
        return true;
    }

    void after_move() {
        if (g.won() && !h.flying() && !cascading_ && !result_.shown) {
            start_cascade();
        }
    }

    // A tap on a card: the cards from it up go to their best place.
    void tap_card(int p, int count, Screen from_screen) {
        const int dst = g.best_target(p, count);
        if (dst < 0) {
            h.haptic(kit::App::Haptic::Edge);
            h.sfx(Sfx::Error, .35);
            return;
        }
        Screen s;
        Box from = card_box(p, g.size(p) - count, s);
        if (p == sol::Waste && from_screen == Screen::Bottom) {
            from = mini_waste(), s = Screen::Bottom;
        }
        do_move(p, count, dst, true, from, s);
    }

    void start_auto() {
        if (!g.can_auto()) {
            h.haptic(kit::App::Haptic::Edge);
            return;
        }
        auto_running_ = true;
        h.haptic(kit::App::Haptic::Select);
        auto_next();
    }

    void auto_next() {
        int src = -1, dst = -1;
        if (!g.auto_step(src, dst)) {
            auto_running_ = false;
            return;
        }
        Screen s;
        const Box from = card_box(src, g.size(src) - 1, s);
        do_move(src, 1, dst, true, from, s);
        if (!h.animations()) {
            auto_next();
        }
    }

    // ---- the pad ---------------------------------------------------------------------------------------------
    static int top_of_column(int col) {
        static const int m[7] = {sol::Stock,     sol::Waste,     sol::Waste,    sol::Found,
                                 sol::Found + 1, sol::Found + 2, sol::Found + 3};
        return m[col];
    }

    static int column_under(int p) {
        if (p == sol::Stock) {
            return 0;
        }
        if (p == sol::Waste) {
            return 1;
        }
        return p - sol::Found + 3;
    }

    void buttons(const kit::Input& in) {
        if (!in.buttons_used) {
            return;
        }
        bool moved = false;
        if (in.pressed(Button::Left) || in.pressed(Button::Right)) {
            const int d = in.pressed(Button::Left) ? -1 : 1;
            if (sol::is_tab(cur_)) {
                cur_ = sol::Tab + (cur_ - sol::Tab + d + 7) % 7;
            } else {
                static const int row[6] = {sol::Stock,     sol::Waste,     sol::Found,
                                           sol::Found + 1, sol::Found + 2, sol::Found + 3};
                int i = 0;
                while (row[i] != cur_) {
                    i++;
                }
                cur_ = row[(i + d + 6) % 6];
            }
            depth_ = 0;
            moved = true;
        }
        if (in.pressed(Button::Up)) {
            if (sol::is_tab(cur_) && held_ < 0 && depth_ + 1 < g.up(cur_)) {
                depth_++;
            } else if (sol::is_tab(cur_)) {
                cur_ = top_of_column(cur_ - sol::Tab), depth_ = 0;
            } else {
                h.haptic(kit::App::Haptic::Edge);
            }
            moved = true;
        }
        if (in.pressed(Button::Down)) {
            if (sol::is_tab(cur_) && depth_ > 0) {
                depth_--;
            } else if (!sol::is_tab(cur_)) {
                cur_ = sol::Tab + column_under(cur_), depth_ = 0;
            } else {
                h.haptic(kit::App::Haptic::Edge);
            }
            moved = true;
        }
        if (moved) {
            h.haptic(kit::App::Haptic::Tick);
            h.redraw();
        }
        show_focus_ = true;
        const int count = sol::is_tab(cur_) ? depth_ + 1 : 1;
        if (in.pressed(Button::A)) {
            if (held_ >= 0) {
                if (held_ == cur_) {
                    held_ = -1, h.haptic(kit::App::Haptic::Back);
                } else {
                    Screen s;
                    const Box from = card_box(held_, g.size(held_) - held_count_, s);
                    do_move(held_, held_count_, cur_, true, from, s);
                    depth_ = 0;
                }
            } else if (cur_ == sol::Stock) {
                draw_stock();
            } else if (g.movable(cur_) >= count) {
                held_ = cur_;
                held_count_ = count;
                h.haptic(kit::App::Haptic::Select);
                h.sfx(Sfx::Tap, .5);
            } else {
                h.haptic(kit::App::Haptic::Edge);
            }
            h.redraw();
        }
        if (in.pressed(Button::B) && held_ >= 0) {
            held_ = -1;
            h.haptic(kit::App::Haptic::Back);
            h.redraw();
        }
        if (in.pressed(Button::Y)) {
            if (cur_ == sol::Stock) {
                draw_stock();
            } else if (g.movable(cur_) >= count) {
                held_ = -1;
                tap_card(cur_, count, Screen::Top);
                depth_ = 0;
            }
        }
        if (in.pressed(Button::X)) {
            draw_stock();
        }
        if (in.pressed(Button::L)) {
            undo();
        }
        if (in.pressed(Button::Select) || in.pressed(Button::R)) {
            start_auto();
        }
        if (sol::is_tab(cur_)) {
            depth_ = std::clamp(depth_, 0, std::max(0, g.up(cur_) - 1));
        }
    }

    // ---- touch -----------------------------------------------------------------------------------------------
    // The card under a point on the tableau: column pile and index, or -1.
    bool hit_tableau(int x, int y, int& p, int& index) const {
        const int col = std::clamp((x - tab_x + 3) / tab_pitch, 0, 6);
        p = sol::Tab + col;
        const auto ys = column_ys(p);
        index = -1;
        for (int i = int(ys.size()) - 1; i >= 0; i--) {
            if (y >= ys[size_t(i)] && y < ys[size_t(i)] + CH) {
                index = i;
                break;
            }
        }
        return index >= 0;
    }

    void touch(const kit::Input& in) {
        const auto& t = in.touch;
        if (t.began) {
            show_focus_ = false;
            held_ = -1;
            dragging_ = false;
            drag_src_ = -1;
            press_button_ = -1;
            int p, i;
            if (mini_waste().contains(t.start_x, t.start_y) && g.size(sol::Waste)) {
                drag_src_ = sol::Waste;
                drag_count_ = 1;
                drag_dx_ = t.start_x - mini_waste().x;
                drag_dy_ = t.start_y - mini_waste().y;
            } else if (t.start_y >= tab_y && hit_tableau(t.start_x, t.start_y, p, i) && i >= g.down[size_t(p)]) {
                drag_src_ = p;
                drag_count_ = g.size(p) - i;
                drag_dx_ = t.start_x - column_x(p - sol::Tab);
                drag_dy_ = t.start_y - column_ys(p)[size_t(i)];
            }
            for (int b = 0; b < 4; b++) {
                if (strip_button(b).contains(t.start_x, t.start_y)) {
                    press_button_ = b, press_ = 1;
                }
            }
            h.redraw(Screen::Bottom);
        }
        if (t.down && t.moved && drag_src_ >= 0) {
            dragging_ = true;
            drag_x_ = t.x;
            drag_y_ = t.y;
            h.redraw(Screen::Bottom);
        }
        if (!t.ended) {
            return;
        }
        if (dragging_) {
            dragging_ = false;
            const int src = drag_src_;
            drag_src_ = -1;
            int dst = -1;
            if (t.y < tab_y - 8) { // pushed up off the tableau: home, if it fits
                for (int f = sol::Found; f < sol::Tab; f++) {
                    if (g.can_move(src, drag_count_, f)) {
                        dst = f;
                    }
                }
                if (dst >= 0) {
                    const Box from{t.x - drag_dx_, t.y - drag_dy_, CW, CH};
                    do_move(src, drag_count_, dst, true, from, Screen::Bottom);
                    return;
                }
            } else {
                dst = sol::Tab + std::clamp((t.x - drag_dx_ + CW / 2 - tab_x + 3) / tab_pitch, 0, 6);
            }
            if (dst >= 0 && g.can_move(src, drag_count_, dst)) {
                do_move(src, drag_count_, dst, false);
            } else {
                h.haptic(kit::App::Haptic::Error);
                h.sfx(Sfx::Error, .4);
            }
            h.redraw();
            return;
        }
        drag_src_ = -1;
        if (!t.tap()) {
            return;
        }
        // Strip buttons.
        if (mini_stock().contains(t.x, t.y)) {
            return draw_stock();
        }
        if (mini_waste().contains(t.x, t.y)) {
            if (g.size(sol::Waste)) {
                tap_card(sol::Waste, 1, Screen::Bottom);
            }
            return;
        }
        if (undo_button().contains(t.x, t.y)) {
            return undo();
        }
        if (menu_button().contains(t.x, t.y)) {
            return open_menu();
        }
        if (g.can_auto() && auto_button().contains(t.x, t.y)) {
            return start_auto();
        }
        const bool double_tap =
            h.now() - last_tap_ms_ < 400 && std::abs(t.x - last_tap_x_) < 30 && std::abs(t.y - last_tap_y_) < 30;
        last_tap_ms_ = h.now();
        last_tap_x_ = t.x;
        last_tap_y_ = t.y;
        int p, i;
        if (t.y >= tab_y && hit_tableau(t.x, t.y, p, i) && i >= g.down[size_t(p)]) {
            tap_card(p, g.size(p) - i, Screen::Bottom);
            last_tap_ms_ = 0;
        } else if (double_tap) {
            start_auto();
        }
    }

    Box strip_button(int b) const {
        switch (b) {
        case 0:
            return mini_stock();
        case 1:
            return undo_button();
        case 2:
            return menu_button();
        default:
            return g.can_auto() ? auto_button() : Box{};
        }
    }

    // The RG DS's top panel takes touch: tap the stock, the waste or a foundation.
    void top_touch(const kit::Input& in) {
        const auto& t = in.top_touch;
        if (!t.tap()) {
            return;
        }
        show_focus_ = false;
        if (stock_box().contains(t.x, t.y)) {
            return draw_stock();
        }
        for (int i = 0; i < fanned(); i++) {
            if (waste_box().contains(t.x, t.y) || waste_box(i).contains(t.x, t.y)) {
                return tap_card(sol::Waste, 1, Screen::Top);
            }
        }
        for (int f = 0; f < 4; f++) {
            if (found_box(f).contains(t.x, t.y) && g.size(sol::Found + f)) {
                return tap_card(sol::Found + f, 1, Screen::Top);
            }
        }
    }

    // ---- the cascade -----------------------------------------------------------------------------------------
    void show_result(bool record) {
        if (record) {
            h.stats(stats_key()).record(true, elapsed_);
        }
        const Stats& st = h.stats(stats_key());
        result_.shown = true;
        result_.won = true;
        result_.focus = 0;
        result_.title = h.tr("You won!");
        result_.lines = {{h.tr("Time"), clock_text(elapsed_)},
                         {h.tr("Moves"), std::to_string(g.moves)},
                         {h.tr("Best time"), st.best > 0 ? clock_text(st.best) : "–"},
                         {h.tr("Streak"), std::to_string(st.streak)}};
        appear_ = record && h.animations() ? 0 : 1;
        h.save_soon();
        h.redraw();
    }

    void start_cascade() {
        auto_running_ = menu_.open = false;
        h.sfx(Sfx::Win);
        h.haptic(kit::App::Haptic::Notify);
        h.stats(stats_key()).record(true, elapsed_);
        if (!h.animations()) {
            return show_result(false);
        }
        cascading_ = true;
        cascade_.clear();
        cascade_t_ = launch_t_ = 0;
        launched_ = 0;
        trail_top_ = Canvas();
        trail_bottom_ = Canvas();
        h.redraw();
        h.animate();
    }

    void step_cascade(const kit::Input& in, double dt) {
        h.animate();
        if (trail_top_.w() == 0 || trail_bottom_.w() == 0) { // wait for the first frame drawn into the trails
            h.redraw();
            return;
        }
        if (in.any() && cascade_t_ > .4) {
            cascading_ = false;
            return show_result(false);
        }
        cascade_t_ += dt;
        launch_t_ -= dt;
        // A card leaves a foundation every half second, kings first, the piles in turn.
        if (launched_ < 52 && launch_t_ <= 0) {
            const int f = launched_ % 4, r = 12 - launched_ / 4;
            Rng rng(uint64_t(launched_ + 7) * 977);
            const Box b = found_box(f);
            const double vx = (rng.below(2) ? 1 : -1) * (170 + rng.below(240));
            cascade_.push_back({f * 13 + r, double(b.x), double(b.y), vx, -double(60 + rng.below(320))});
            // The foundation shows the card under it now.
            if (r > 0) {
                draw_card(trail_top_, h, b.x, b.y, TW, TH, f * 13 + r - 1, true, 0);
            } else {
                draw_slot(trail_top_, h, b.x, b.y, TW, TH, "A");
            }
            launched_++;
            launch_t_ = .32;
        }
        const double floor = kit::stage_h - TH, gravity = 1400;
        for (auto& f : cascade_) {
            // Small steps, so the trail is a run of overlapping cards.
            const int steps = std::max(1, int(dt * 120));
            for (int s = 0; s < steps; s++) {
                const double d = dt / steps;
                f.vy += gravity * d;
                f.x += f.vx * d;
                f.y += f.vy * d;
                if (f.y > floor) {
                    f.y = floor;
                    f.vy = -f.vy * .72;
                }
                stamp(f);
            }
        }
        cascade_.erase(std::remove_if(cascade_.begin(), cascade_.end(),
                                      [](const Falling& f) { return f.x < -TW - 4 || f.x > 644; }),
                       cascade_.end());
        h.redraw();
        if ((launched_ >= 52 && cascade_.empty()) || cascade_t_ > 40) {
            cascading_ = false;
            show_result(false);
        }
    }

    void stamp(const Falling& f) {
        const int x = int(f.x), y = int(f.y);
        if (y < kit::layout_h) {
            draw_card(trail_top_, h, x, y, TW, TH, f.card, true, 0);
        }
        const int by = kit::panel_y(Screen::Bottom, y);
        if (by + TH > 0) {
            draw_card(trail_bottom_, h, x, by, TW, TH, f.card, true, 0);
        }
    }

    // ---- drawing helpers ---------------------------------------------------------------------------------------
    void draw_pile_top(Canvas& c, int p) const;

    void focus_ring(Canvas& c, Box b, bool lit) const {
        const auto& l = h.look();
        const Rgb ink = lit ? l.accent : play::mix(l.accent, l.background, 90);
        const int r = 12;
        c.rounded_rect(b.x - 5, b.y - 5, b.w + 10, b.h + 10, r + 4, ink);
        c.rounded_rect(b.x - 2, b.y - 2, b.w + 4, b.h + 4, r, l.background);
    }
};

inline void SolitaireView::draw_pile_top(Canvas& c, int p) const {
    // A top-panel pile: the stock, the waste (fanned for Draw 3) or a foundation.
    const int shown = g.size(p) - hidden_[size_t(p)];
    if (p == sol::Stock) {
        const Box b = stock_box();
        if (shown <= 0) {
            draw_slot(c, h, b.x, b.y, b.w, b.h, "");
            if (g.size(sol::Waste)) {
                draw_glyph(c, Glyph::Restart, b.x + b.w / 2.0, b.y + b.h / 2.0, 44, h.look().line);
            }
            return;
        }
        // A little depth: one edge for every eight cards.
        for (int i = std::min(3, (shown - 1) / 8); i >= 0; i--) {
            draw_card(c, h, b.x + i * 2, b.y - i * 2, b.w, b.h, 0, false);
        }
        return;
    }
    if (p == sol::Waste) {
        const Box b0 = waste_box(0);
        if (shown <= 0) {
            return draw_slot(c, h, b0.x, b0.y, b0.w, b0.h, "");
        }
        const int n = std::min(fanned(), shown);
        const int under = shown - n;
        if (under > 0) {
            draw_card(c, h, b0.x, b0.y, b0.w, b0.h, g.card(p, under - 1), true);
        }
        for (int i = 0; i < n; i++) {
            const Box b = waste_box(i);
            draw_card(c, h, b.x, b.y, b.w, b.h, g.card(p, under + i), true);
        }
        return;
    }
    const Box b = found_box(p - sol::Found);
    if (shown <= 0) {
        draw_slot(c, h, b.x, b.y, b.w, b.h, "A");
        return;
    }
    if (shown > 1) {
        draw_card(c, h, b.x, b.y, b.w, b.h, g.card(p, shown - 2), true, 0);
    }
    draw_card(c, h, b.x, b.y, b.w, b.h, g.card(p, shown - 1), true);
}

inline void SolitaireView::draw_top(Canvas& c) {
    const auto& l = h.look();
    if (cascading_ && trail_top_.w()) {
        c.paste(trail_top_, 0, 0);
        return;
    }
    c.fill(l.background);
    // A soft felt band behind the foundations, by the hinge.
    c.rounded_rect(84, 284, 472, 160, 22, l.panel, l.dark ? 140 : 110);
    header(c, h, h.tr("Solitaire"), g.three ? h.tr("Draw 3") : h.tr("Draw 1"));
    for (int p = 0; p < sol::Tab; p++) {
        draw_pile_top(c, p);
    }
    // The time and the counters beside the waste.
    const int rx = 616;
    kit::text(c, h.font(), rx, 104, clock_text(elapsed_), 36, l.ink, 1);
    kit::text(c, h.font(), rx, 140, h.trf("{0} moves", {std::to_string(g.moves)}), 20, l.muted, 1);
    kit::text(c, h.font(), rx, 170, h.trf("Pass {0}", {std::to_string(g.pass)}), 20, l.muted, 1);
    kit::text(c, h.font(), rx, 236, h.trf("Deal {0}", {std::to_string(g.seed % 100000)}), 16, l.line, 1);
    // The pad's cursor and the held cards on this panel.
    if (show_focus_ && !sol::is_tab(cur_)) {
        Screen s;
        Box b = card_box(cur_, std::max(0, g.size(cur_) - 1), s);
        if (cur_ == sol::Waste) {
            b = waste_box();
        }
        focus_ring(c, b, true);
        draw_pile_top(c, cur_);
    }
    if (held_ >= 0 && !sol::is_tab(held_)) {
        const Box b = held_ == sol::Waste ? waste_box() : found_box(held_ - sol::Found);
        c.rounded_rect(b.x - 3, b.y - 3, b.w + 6, b.h + 6, 13, l.accent);
        draw_card(c, h, b.x, b.y - 10, b.w, b.h, g.top(held_), true, 120);
    }
    if (result_.shown) {
        kit::text(c, h.font(), 320, 250, h.tr("Every card is home"), 24, l.accent, 0);
    }
    if (cascading_) { // the first frame of the cascade is the board its trail is drawn over
        trail_top_.resize_like(c, 640, 480);
        trail_top_.paste(c, 0, 0);
        return;
    }
    std::vector<kit::Hint> hints;
    if (menu_.open || result_.shown) {
        hints = {{"A", h.tr("Choose")}, {"B", h.tr("Back")}};
    } else if (held_ >= 0) {
        hints = {{"A", h.tr("Put down")}, {"B", h.tr("Cancel")}};
    } else {
        hints = {{"A", h.tr("Pick up")}, {"Y", h.tr("Best place")}, {"X", h.tr("Draw")}, {"L", h.tr("Undo")}};
        if (g.can_auto()) {
            hints.push_back({"SELECT", h.tr("Finish")});
        } else {
            hints.push_back({"START", h.tr("Menu")});
        }
    }
    kit::key_hints(c, l, h.font(), 320, 464, hints, 0, 16);
}

inline void SolitaireView::draw_bottom(Canvas& c) {
    const auto& l = h.look();
    if (cascading_ && trail_bottom_.w()) {
        c.paste(trail_bottom_, 0, 0);
        return;
    }
    play::backdrop(c, l);
    // The strip: the stock and the waste's top card, the finish button, undo and the menu.
    {
        const Box s = mini_stock();
        const double pr = press_button_ == 0 ? press_ : 0;
        if (g.size(sol::Stock)) {
            draw_card(c, h, s.x, s.y + int(2 * pr), s.w, s.h, 0, false);
        } else {
            draw_slot(c, h, s.x, s.y, s.w, s.h, "");
            if (g.size(sol::Waste)) {
                draw_glyph(c, Glyph::Restart, s.x + s.w / 2.0, s.y + s.h / 2.0, 30, l.line);
            }
        }
        if (g.size(sol::Stock)) {
            const std::string n = std::to_string(g.size(sol::Stock));
            const int w = h.font().measure(n, 16) + 12;
            c.rounded_rect(s.x + s.w - w + 6, s.y + s.h - 18, w, 22, 11, l.panel);
            kit::text(c, h.font(), s.x + s.w - w / 2 + 6, h.font().centred(16, s.y + s.h - 7), n, 16, l.ink, 0);
        }
        const Box w = mini_waste();
        const bool waste_dragged = dragging_ && drag_src_ == sol::Waste;
        const int shown = g.size(sol::Waste) - hidden_[sol::Waste] - (waste_dragged ? 1 : 0);
        if (shown > 0) {
            draw_card(c, h, w.x, w.y, w.w, w.h, g.card(sol::Waste, shown - 1), true);
        } else {
            draw_slot(c, h, w.x, w.y, w.w, w.h, "");
        }
        if (g.can_auto()) {
            const Box a = auto_button();
            play::raised(c, l, a.x, a.y, a.w, a.h, 14, l.accent, press_button_ == 3 ? press_ : 0);
            draw_glyph(c, Glyph::Auto, a.x + 28, a.y + a.h / 2.0, 30, l.on_accent);
            label_text(c, h, a.x + 50, a.y + a.h / 2, a.w - 56, h.tr("Finish"), l.on_accent);
        } else {
            note_text(c, h, 140, 40, 340, h.tr("Push a card up to send it home"), -1);
        }
        tool_button(c, h, undo_button(), Glyph::Undo, "", false, false, press_button_ == 1 ? press_ : 0,
                    !undo_.empty());
        tool_button(c, h, menu_button(), Glyph::Menu, "", false, false, press_button_ == 2 ? press_ : 0);
    }
    // The tableau.
    for (int col = 0; col < 7; col++) {
        const int p = sol::Tab + col;
        const auto ys = column_ys(p);
        const int x = column_x(col);
        int n = g.size(p) - hidden_[size_t(p)];
        if (dragging_ && drag_src_ == p) {
            n -= drag_count_;
        }
        const bool cursor_here = show_focus_ && cur_ == p;
        if (cursor_here) {
            const int i = std::max(0, g.size(p) - 1 - depth_);
            const int y0 = g.size(p) ? ys[size_t(i)] : tab_y;
            const int y1 = g.size(p) ? ys.back() + CH : tab_y + CH;
            focus_ring(c, {x, y0, CW, y1 - y0}, true);
        }
        if (n <= 0) {
            draw_slot(c, h, x, tab_y, CW, CH, "K");
        }
        for (int i = 0; i < n; i++) {
            int y = ys[size_t(i)];
            const bool lifted = held_ == p && i >= g.size(p) - held_count_;
            if (lifted) {
                y -= 10;
                if (i == g.size(p) - held_count_) {
                    c.rounded_rect(x - 3, y - 3, CW + 6, CH + 6, 13, l.accent);
                }
            }
            draw_card(c, h, x, y, CW, CH, g.card(p, i), i >= g.down[size_t(p)]);
        }
    }
    // The dragged cards ride the finger.
    if (dragging_ && drag_src_ >= 0) {
        const int x = drag_x_ - drag_dx_, y = drag_y_ - drag_dy_;
        const int first = g.size(drag_src_) - drag_count_;
        for (int i = 0; i < drag_count_; i++) {
            draw_card(c, h, x, y + i * 30, CW, CH, g.card(drag_src_, first + i), true, 140);
        }
    }
    if (cascading_) {
        trail_bottom_.resize_like(c, 640, 480);
        trail_bottom_.paste(c, 0, 0);
        return;
    }
    menu_.draw(c, h);
    result_.draw(c, h, ease_appear());
}

} // namespace puzzles
