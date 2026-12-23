// SPDX-License-Identifier: GPL-3.0-or-later
// Sudoku. The top panel shows the whole grid (the chosen digit lit everywhere, the box being played outlined), the
// time, mistakes and hints; the bottom panel is the 3x3 box you are in, big enough for a finger, with its pencil
// marks, a little map of the nine boxes, the digit pad and the tools. When a row, column or box is finished, the
// digit that finished it flies up across the hinge and the whole unit lifts and shines on the grid above.
//
// sud:: is the rules alone: a solution counter (bit masks, fewest candidates first), a grader that solves the way a
// person does and reports the hardest technique it needed (1 singles, 2 locked candidates, 3 pairs and triples,
// 4 X-wing, swordfish and XY-wing), and a generator that carves a random full grid down while the puzzle stays
// unique and no harder than asked, until it needs exactly the technique asked for. It runs on a worker thread.
#pragma once
#include "common.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <memory>
#include <thread>

namespace puzzles {

namespace sud {

using Grid = std::array<uint8_t, 81>;
constexpr uint16_t all = 0x3FE; // digits 1..9 as bits 1..9

inline int popcount(unsigned v) {
    return __builtin_popcount(v);
}

inline int lowest(unsigned v) {
    return __builtin_ctz(v);
}

struct Tables {
    int unit[27][9];   // rows 0-8, columns 9-17, boxes 18-26
    int of[81][3];     // a cell's row, column and box unit
    int peers[81][20]; // the 20 cells that see it
};

inline const Tables& tables() {
    static const Tables t = [] {
        Tables t{};
        for (int i = 0; i < 81; i++) {
            const int r = i / 9, c = i % 9, b = r / 3 * 3 + c / 3;
            t.of[i][0] = r, t.of[i][1] = 9 + c, t.of[i][2] = 18 + b;
        }
        int fill[27] = {};
        for (int i = 0; i < 81; i++) {
            for (int k = 0; k < 3; k++) {
                t.unit[t.of[i][k]][fill[t.of[i][k]]++] = i;
            }
        }
        for (int i = 0; i < 81; i++) {
            int n = 0;
            for (int j = 0; j < 81; j++) {
                if (j == i) {
                    continue;
                }
                if (t.of[i][0] == t.of[j][0] || t.of[i][1] == t.of[j][1] || t.of[i][2] == t.of[j][2]) {
                    t.peers[i][n++] = j;
                }
            }
        }
        return t;
    }();
    return t;
}

inline int box_of(int i) {
    return i / 27 * 3 + i % 9 / 3;
}

// ---- counting solutions ----------------------------------------------------------------------------------------

struct Counter {
    uint16_t row[9] = {}, col[9] = {}, box[9] = {};
    Grid g{};
    int limit = 2, found = 0;
    Grid first{};
    Rng* rng = nullptr; // random digit order (filling a fresh grid)

    bool init(const Grid& in) {
        g = in;
        for (int i = 0; i < 81; i++) {
            if (!g[size_t(i)]) {
                continue;
            }
            const uint16_t b = uint16_t(1u << g[size_t(i)]);
            const int r = i / 9, c = i % 9, x = box_of(i);
            if ((row[r] | col[c] | box[x]) & b) {
                return false;
            }
            row[r] |= b, col[c] |= b, box[x] |= b;
        }
        return true;
    }

    void search() {
        if (found >= limit) {
            return;
        }
        int best = -1, best_n = 10;
        uint16_t best_m = 0;
        for (int i = 0; i < 81; i++) {
            if (g[size_t(i)]) {
                continue;
            }
            const uint16_t m = uint16_t(all & ~(row[i / 9] | col[i % 9] | box[box_of(i)]));
            const int n = popcount(m);
            if (n == 0) {
                return;
            }
            if (n < best_n) {
                best = i, best_n = n, best_m = m;
            }
            if (n == 1) {
                break;
            }
        }
        if (best < 0) {
            if (!found) {
                first = g;
            }
            found++;
            return;
        }
        int digits[9], n = 0;
        for (int d = 1; d <= 9; d++) {
            if (best_m & (1u << d)) {
                digits[n++] = d;
            }
        }
        if (rng) {
            for (int i = n - 1; i > 0; i--) {
                std::swap(digits[i], digits[rng->below(i + 1)]);
            }
        }
        const int r = best / 9, c = best % 9, x = box_of(best);
        for (int k = 0; k < n && found < limit; k++) {
            const uint16_t b = uint16_t(1u << digits[k]);
            g[size_t(best)] = uint8_t(digits[k]);
            row[r] |= b, col[c] |= b, box[x] |= b;
            search();
            row[r] &= uint16_t(~b), col[c] &= uint16_t(~b), box[x] &= uint16_t(~b);
        }
        g[size_t(best)] = 0;
    }
};

// 0, 1 or `limit` (more than one).
inline int count_solutions(const Grid& g, int limit = 2) {
    Counter c;
    c.limit = limit;
    if (!c.init(g)) {
        return 0;
    }
    c.search();
    return c.found;
}

inline bool solve(const Grid& g, Grid& out) {
    Counter c;
    c.limit = 1;
    if (!c.init(g)) {
        return false;
    }
    c.search();
    out = c.first;
    return c.found == 1;
}

inline Grid random_full(Rng& rng) {
    Counter c;
    c.limit = 1;
    c.rng = &rng;
    c.search();
    return c.first;
}

// ---- solving as a person does ----------------------------------------------------------------------------------

struct Logic {
    Grid g{};
    uint16_t cand[81] = {};
    int filled = 0;
    bool bad = false;

    void init(const Grid& p) {
        g.fill(0);
        filled = 0;
        bad = false;
        for (auto& c : cand) {
            c = all;
        }
        for (int i = 0; i < 81; i++) {
            if (p[size_t(i)]) {
                place(i, p[size_t(i)]);
            }
        }
    }

    void place(int i, int d) {
        if (!(cand[i] & (1u << d)) && cand[i]) {
            bad = true;
        }
        g[size_t(i)] = uint8_t(d);
        cand[i] = 0;
        filled++;
        for (int p : tables().peers[i]) {
            cand[p] &= uint16_t(~(1u << d));
            if (!g[size_t(p)] && !cand[p]) {
                bad = true;
            }
        }
    }

    bool eliminate(int i, uint16_t m) {
        if (g[size_t(i)] || !(cand[i] & m)) {
            return false;
        }
        cand[i] &= uint16_t(~m);
        if (!cand[i]) {
            bad = true;
        }
        return true;
    }

    // Naked singles (a cell with one candidate) and hidden singles (a digit with one place in a unit).
    bool singles() {
        bool any = false;
        for (int i = 0; i < 81; i++) {
            if (!g[size_t(i)] && popcount(cand[i]) == 1) {
                place(i, lowest(cand[i])), any = true;
            }
        }
        if (any) {
            return true;
        }
        for (int u = 0; u < 27; u++) {
            for (int d = 1; d <= 9; d++) {
                int at = -1, n = 0;
                bool placed = false;
                for (int i : tables().unit[u]) {
                    if (g[size_t(i)] == d) {
                        placed = true;
                    }
                    if (cand[i] & (1u << d)) {
                        at = i, n++;
                    }
                }
                if (placed) {
                    continue;
                }
                if (n == 0) {
                    bad = true;
                    return false;
                }
                if (n == 1) {
                    place(at, d);
                    return true;
                }
            }
        }
        return false;
    }

    // Pointing (a digit in a box confined to one line) and claiming (in a line confined to one box).
    bool locked() {
        bool any = false;
        for (int d = 1; d <= 9; d++) {
            const uint16_t b = uint16_t(1u << d);
            for (int u = 0; u < 27; u++) {
                int cells[9], n = 0;
                for (int i : tables().unit[u]) {
                    if (cand[i] & b) {
                        cells[n++] = i;
                    }
                }
                if (n < 2) {
                    continue;
                }
                for (int k = 0; k < 3; k++) {
                    const int other = tables().of[cells[0]][k];
                    if (other == u) {
                        continue;
                    }
                    if ((u < 18) == (other < 18)) {
                        continue; // box against line, line against box
                    }
                    bool same = true;
                    for (int j = 1; j < n; j++) {
                        same &= tables().of[cells[j]][k] == other;
                    }
                    if (!same) {
                        continue;
                    }
                    for (int i : tables().unit[other]) {
                        bool inside = false;
                        for (int j = 0; j < n; j++) {
                            inside |= cells[j] == i;
                        }
                        if (!inside) {
                            any |= eliminate(i, b);
                        }
                    }
                    if (any) {
                        return true;
                    }
                }
            }
        }
        return any;
    }

    // Naked and hidden pairs and triples.
    bool subsets() {
        for (int size = 2; size <= 3; size++) {
            for (int u = 0; u < 27; u++) {
                int cells[9], n = 0;
                for (int i : tables().unit[u]) {
                    if (!g[size_t(i)]) {
                        cells[n++] = i;
                    }
                }
                if (n <= size) {
                    continue;
                }
                // Naked: `size` cells whose candidates together are `size` digits.
                for (int a = 0; a < n; a++) {
                    for (int b = a + 1; b < n; b++) {
                        for (int c = size == 3 ? b + 1 : n; c < n || (size == 2 && c == n); c++) {
                            uint16_t m = cand[cells[a]] | cand[cells[b]];
                            if (size == 3) {
                                m |= cand[cells[c]];
                            }
                            if (popcount(m) != size) {
                                if (size == 2) {
                                    break;
                                }
                                continue;
                            }
                            bool any = false;
                            for (int j = 0; j < n; j++) {
                                if (j != a && j != b && (size == 2 || j != c)) {
                                    any |= eliminate(cells[j], m);
                                }
                            }
                            if (any) {
                                return true;
                            }
                            if (size == 2) {
                                break;
                            }
                        }
                    }
                }
                // Hidden: `size` digits that fit only in `size` cells.
                uint16_t where[10] = {}; // cell bits (index into cells) per digit
                for (int j = 0; j < n; j++) {
                    for (int d = 1; d <= 9; d++) {
                        if (cand[cells[j]] & (1u << d)) {
                            where[d] |= uint16_t(1u << j);
                        }
                    }
                }
                int digits[9], nd = 0;
                for (int d = 1; d <= 9; d++) {
                    if (where[d] && popcount(where[d]) <= size) {
                        digits[nd++] = d;
                    }
                }
                for (int a = 0; a < nd; a++) {
                    for (int b = a + 1; b < nd; b++) {
                        for (int c = size == 3 ? b + 1 : nd; c < nd || (size == 2 && c == nd); c++) {
                            uint16_t at = where[digits[a]] | where[digits[b]];
                            uint16_t keep = uint16_t((1u << digits[a]) | (1u << digits[b]));
                            if (size == 3) {
                                at |= where[digits[c]], keep |= uint16_t(1u << digits[c]);
                            }
                            if (popcount(at) == size) {
                                bool any = false;
                                for (int j = 0; j < n; j++) {
                                    if (at & (1u << j)) {
                                        any |= eliminate(cells[j], uint16_t(all & ~keep));
                                    }
                                }
                                if (any) {
                                    return true;
                                }
                            }
                            if (size == 2) {
                                break;
                            }
                        }
                    }
                }
            }
        }
        return false;
    }

    // X-wing and swordfish, by rows and by columns.
    bool fish() {
        for (int size = 2; size <= 3; size++) {
            for (int d = 1; d <= 9; d++) {
                for (int dir = 0; dir < 2; dir++) {
                    const uint16_t b = uint16_t(1u << d);
                    uint16_t lines[9] = {}; // positions across, per line
                    int base[9], nb = 0;
                    for (int L = 0; L < 9; L++) {
                        for (int k = 0; k < 9; k++) {
                            const int i = dir == 0 ? L * 9 + k : k * 9 + L;
                            if (cand[i] & b) {
                                lines[L] |= uint16_t(1u << k);
                            }
                        }
                        const int n = popcount(lines[L]);
                        if (n >= 2 && n <= size) {
                            base[nb++] = L;
                        }
                    }
                    for (int a = 0; a < nb; a++) {
                        for (int bb = a + 1; bb < nb; bb++) {
                            for (int c = size == 3 ? bb + 1 : nb; c < nb || (size == 2 && c == nb); c++) {
                                uint16_t cover = lines[base[a]] | lines[base[bb]];
                                if (size == 3) {
                                    cover |= lines[base[c]];
                                }
                                if (popcount(cover) == size) {
                                    bool any = false;
                                    for (int L = 0; L < 9; L++) {
                                        if (L == base[a] || L == base[bb] || (size == 3 && L == base[c])) {
                                            continue;
                                        }
                                        for (int k = 0; k < 9; k++) {
                                            if (cover & (1u << k)) {
                                                any |= eliminate(dir == 0 ? L * 9 + k : k * 9 + L, b);
                                            }
                                        }
                                    }
                                    if (any) {
                                        return true;
                                    }
                                }
                                if (size == 2) {
                                    break;
                                }
                            }
                        }
                    }
                }
            }
        }
        return false;
    }

    static bool sees(int a, int b) {
        const auto& t = tables();
        return a != b && (t.of[a][0] == t.of[b][0] || t.of[a][1] == t.of[b][1] || t.of[a][2] == t.of[b][2]);
    }

    bool xy_wing() {
        for (int p = 0; p < 81; p++) {
            if (popcount(cand[p]) != 2) {
                continue;
            }
            for (int a : tables().peers[p]) {
                if (popcount(cand[a]) != 2 || cand[a] == cand[p] || popcount(cand[a] & cand[p]) != 1) {
                    continue;
                }
                for (int b : tables().peers[p]) {
                    if (b <= a || popcount(cand[b]) != 2 || cand[b] == cand[p] || cand[b] == cand[a]) {
                        continue;
                    }
                    if (popcount(cand[b] & cand[p]) != 1) {
                        continue;
                    }
                    const uint16_t z = cand[a] & cand[b];
                    if (popcount(z) != 1 || (z & cand[p]) || (cand[a] | cand[b] | cand[p]) != (cand[p] | z)) {
                        continue;
                    }
                    bool any = false;
                    for (int i = 0; i < 81; i++) {
                        if (i != a && i != b && sees(i, a) && sees(i, b)) {
                            any |= eliminate(i, z);
                        }
                    }
                    if (any) {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    // Solves with techniques up to `max_level`; returns the hardest one needed, 0 when stuck (or contradicted).
    int solve(int max_level) {
        int used = 1;
        while (filled < 81 && !bad) {
            if (singles()) {
                continue;
            }
            if (bad) {
                break;
            }
            if (max_level >= 2 && locked()) {
                used = std::max(used, 2);
                continue;
            }
            if (max_level >= 3 && subsets()) {
                used = std::max(used, 3);
                continue;
            }
            if (max_level >= 4 && (fish() || xy_wing())) {
                used = std::max(used, 4);
                continue;
            }
            break;
        }
        return filled == 81 && !bad ? used : 0;
    }
};

// 1..4 the hardest technique needed; 5 when the techniques here do not solve it.
inline int grade(const Grid& p) {
    Logic L;
    L.init(p);
    const int r = L.solve(4);
    return r ? r : 5;
}

inline bool solvable_up_to(const Grid& p, int level) {
    Logic L;
    L.init(p);
    return L.solve(level) != 0;
}

struct Puzzle {
    Grid given{}, solution{};
    int level = 1, attempts = 0;

    int clues() const {
        int n = 0;
        for (auto v : given) {
            n += v != 0;
        }
        return n;
    }
};

// Easy 1, Medium 2, Hard 3, Expert 4. `cancel` (when given) stops it early with what it has.
inline Puzzle generate(int level, uint64_t seed, const std::atomic<bool>* cancel = nullptr) {
    level = std::clamp(level, 1, 4);
    Rng rng(seed);
    Puzzle best;
    for (int attempt = 1; attempt <= 400; attempt++) {
        if (cancel && *cancel) {
            break;
        }
        const Grid full = random_full(rng);
        Grid p = full;
        std::vector<int> order;
        for (int i = 0; i <= 40; i++) {
            order.push_back(i);
        }
        rng.shuffle(order);
        int clues = 81;
        const int floor = level == 1 ? 36 : 17;
        for (int i : order) {
            if (clues <= floor || (cancel && *cancel)) {
                break;
            }
            const int j = 80 - i;
            const uint8_t a = p[size_t(i)], b = p[size_t(j)];
            p[size_t(i)] = p[size_t(j)] = 0;
            const int removed = i == j ? 1 : 2;
            if (count_solutions(p, 2) != 1 || !solvable_up_to(p, level)) {
                p[size_t(i)] = a, p[size_t(j)] = b;
                continue;
            }
            clues -= removed;
        }
        const int g = grade(p);
        best.given = p;
        best.solution = full;
        best.level = g;
        best.attempts = attempt;
        if (g == level) {
            return best;
        }
    }
    return best;
}

inline std::string grid_text(const Grid& g) {
    std::string s(81, '0');
    for (int i = 0; i < 81; i++) {
        s[size_t(i)] = char('0' + g[size_t(i)]);
    }
    return s;
}

inline bool grid_from(const std::string& s, Grid& g) {
    if (s.size() != 81) {
        return false;
    }
    for (int i = 0; i < 81; i++) {
        if (s[size_t(i)] < '0' || s[size_t(i)] > '9') {
            return false;
        }
        g[size_t(i)] = uint8_t(s[size_t(i)] - '0');
    }
    return true;
}

} // namespace sud

// ---------------------------------------------------------------------------------------------------------------

class SudokuView : public View {
public:
    explicit SudokuView(Host& host) : View(host) {}

    ~SudokuView() override { stop_worker(); }

    // The board.
    sud::Grid given{}, solution{}, value{};
    std::array<uint16_t, 81> notes{};
    int level = 1, next_level = 1;
    int mistakes = 0, hints = 0;
    double elapsed = 0;
    bool won = false;

    static const char* level_name(int l) {
        static const char* n[] = {"", "Easy", "Medium", "Hard", "Expert"};
        return n[std::clamp(l, 1, 4)];
    }

    // ---- layout ----------------------------------------------------------------------------------------------
    static constexpr int TC = 45, tx = 20, ty = 18;  // the top grid
    static constexpr int BC = 104, bx = 16, by = 12; // the big box below

    static Box top_cell(int i) { return {tx + i % 9 * TC + i % 9 / 3 * 4, ty + i / 9 * TC + i / 9 / 3 * 4, TC, TC}; }

    Box big_cell(int k) const { return {bx + k % 3 * BC, by + k / 3 * BC, BC, BC}; } // k 0..8 in the box

    static Box key_box(int d) { return {344 + (d - 1) % 3 * 96, 12 + (d - 1) / 3 * 107, 88, 98}; }

    static Box map_cell(int b) { return {16 + b % 3 * 44, 344 + b / 3 * 44, 42, 42}; }

    static Box tool_box(int t) { return {154 + t * 96, 352, 92, 104}; }

    int box_cell(int k) const { // the grid index of the box's k-th cell
        const int b = sud::box_of(sel_);
        return (b / 3 * 3 + k / 3) * 9 + b % 3 * 3 + k % 3;
    }

    // ---- state -----------------------------------------------------------------------------------------------
    bool in_progress() const override { return has_game() && !won && started_; }

    double seconds() const override { return elapsed; }

    bool has_game() const { return solution[0] != 0; }

    bool wrong(int i) const { return value[size_t(i)] && !given[size_t(i)] && value[size_t(i)] != solution[size_t(i)]; }

    int digit(int i) const { return given[size_t(i)] ? given[size_t(i)] : value[size_t(i)]; }

    int placed(int d) const { // how many of digit d are right on the board
        int n = 0;
        for (int i = 0; i < 81; i++) {
            n += digit(i) == d && !wrong(i);
        }
        return n;
    }

    void enter() override {
        if (!waiting_ && (!has_game() || (won && !restore_result_))) {
            start_new(next_level, false);
        }
        h.redraw();
    }

    void leave() override {
        menu_.open = false;
        result_ = Result{};
        restore_result_ = false;
    }

    void load(const kit::Store& s) override {
        sud::grid_from(s.get("sud.given"), given);
        sud::grid_from(s.get("sud.solution"), solution);
        sud::grid_from(s.get("sud.value"), value);
        const auto n = split(s.get("sud.notes"), ',');
        for (size_t i = 0; i < 81 && i < n.size(); i++) {
            notes[i] = uint16_t(std::atoi(n[i].c_str()));
        }
        level = int(std::clamp(s.integer("sud.level", 1), 1L, 4L));
        next_level = int(std::clamp(s.integer("sud.next", level), 1L, 4L));
        mistakes = int(s.integer("sud.mistakes", 0));
        hints = int(s.integer("sud.hints", 0));
        elapsed = s.number("sud.time", 0);
        sel_ = int(std::clamp(s.integer("sud.sel", 40), 0L, 80L));
        chosen_ = int(std::clamp(s.integer("sud.chosen", 0), 0L, 9L));
        pencil_ = s.integer("sud.pencil", 0) != 0;
        started_ = s.integer("sud.started", 0) != 0;
        won = has_game() && solved();
        undo_ = s.list("sud.undo");
        for (int l = 1; l <= 4; l++) {
            spare_[l] = s.get("sud.spare" + std::to_string(l));
        }
        mark_ = digit(sel_);
        restore_result_ = won && s.integer("sud.result", 0); // shown on the first step (no kit calls here)
    }

    void save(kit::Store& s) const override {
        s.set("sud.given", sud::grid_text(given));
        s.set("sud.solution", sud::grid_text(solution));
        s.set("sud.value", sud::grid_text(value));
        s.set("sud.notes", notes_text());
        s.set("sud.level", level);
        s.set("sud.next", next_level);
        s.set("sud.mistakes", mistakes);
        s.set("sud.hints", hints);
        s.set("sud.time", elapsed);
        s.set("sud.sel", sel_);
        s.set("sud.chosen", chosen_);
        s.set("sud.pencil", pencil_);
        s.set("sud.started", started_);
        s.set("sud.result", result_.shown || restore_result_);
        std::vector<std::string> u(undo_.end() - long(std::min<size_t>(undo_.size(), 40)), undo_.end());
        s.set_list("sud.undo", u);
        for (int l = 1; l <= 4; l++) {
            s.set("sud.spare" + std::to_string(l), spare_[l]);
        }
    }

    void update(const kit::Input& in, double dt) override {
        const double played = play_clock_.step(h.now());
        if (restore_result_) {
            restore_result_ = false;
            show_result(false);
        }
        poll_worker();
        animate_shine(dt);
        if (waiting_) {
            h.animate();
            h.redraw();
            return;
        }
        if (result_.shown) {
            if (appear_ < 1) {
                appear_ = h.animations() ? std::min(1.0, appear_ + dt * 4) : 1;
                h.animate();
                h.redraw(Screen::Bottom);
            }
            const int r = result_.update(h, in);
            if (r == 1) {
                start_new(next_level, false);
            }
            if (r == 2) {
                h.go_hub();
            }
            return;
        }
        if (menu_.open) {
            const std::string id = menu_.update(h, in);
            if (id == "choice") {
                next_level = menu_.item("level")->choice + 1;
                h.set_sounds(menu_.item("sounds")->choice == 0);
                h.save_soon();
            } else if (id == "new") {
                if (in_progress()) {
                    menu_.ask_new(h);
                } else {
                    start_new(next_level, true);
                }
            } else if (id == "drop") {
                start_new(next_level, true);
            } else if (id == "games") {
                h.go_hub();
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
    }

    void open_menu() {
        menu_.show(
            {{"continue", h.tr("Continue")},
             {"new", h.tr("New game")},
             {"level", h.tr("Level"), {h.tr("Easy"), h.tr("Medium"), h.tr("Hard"), h.tr("Expert")}, next_level - 1},
             {"sounds", h.tr("Sounds"), {h.tr("On"), h.tr("Off")}, h.sounds_on() ? 0 : 1},
             {"games", h.tr("All games")}},
            h.tr("Sudoku"));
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
            stop_worker();
            for (auto& s : spare_) {
                s.clear();
            }
            const int l = w.size() > 1 ? std::atoi(w[1].c_str()) : next_level;
            next_level = std::clamp(l, 1, 4);
            start_new(next_level, false, true);
            return true;
        }
        if (w[0] == "select" && w.size() > 1) {
            return select(std::atoi(w[1].c_str())), true;
        }
        if (w[0] == "put" && w.size() > 1) {
            return put(std::atoi(w[1].c_str())), true;
        }
        if (w[0] == "pencil") {
            return pencil_ = !pencil_, h.redraw(), true;
        }
        if (w[0] == "hint") {
            return hint(), true;
        }
        if (w[0] == "undo") {
            return undo(), true;
        }
        if (w[0] == "menu") {
            return open_menu(), true;
        }
        if (w[0] == "fill" && w.size() > 1) { // fill all but N empty cells correctly (tests, screenshots)
            int leave = std::atoi(w[1].c_str());
            for (int i = 80; i >= 0; i--) {
                if (given[size_t(i)] || value[size_t(i)]) {
                    continue;
                }
                if (leave > 0) {
                    leave--;
                    continue;
                }
                value[size_t(i)] = solution[size_t(i)];
            }
            started_ = true;
            h.redraw();
            return true;
        }
        if (w[0] == "solution") { // put the right digit in the selected cell, as a player would
            if (!given[size_t(sel_)]) {
                chosen_ = solution[size_t(sel_)];
                put(chosen_);
            }
            return true;
        }
        return false;
    }

    std::string dump() const override {
        return "sudoku level=" + std::to_string(level) + " given=" + sud::grid_text(given) +
               " solution=" + sud::grid_text(solution) + " value=" + sud::grid_text(value) +
               " mistakes=" + std::to_string(mistakes) + " hints=" + std::to_string(hints) +
               " won=" + (won ? "1" : "0") + " sel=" + std::to_string(sel_) + " notes=" + notes_text();
    }

private:
    int sel_ = 40, chosen_ = 0; // chosen_: the digit A and the pencil use
    int mark_ = 0;              // the digit under the cursor, lit instead of the chosen one until that changes
    bool pencil_ = false, started_ = false, show_focus_ = false, restore_result_ = false;
    std::vector<std::string> undo_;
    Menu menu_;
    Result result_;
    double appear_ = 1, press_ = 0;
    int press_key_ = -1; // 1..9 digits, 10+ tools
    int hidden_cell_ = -1;
    // Shining units: unit index and its time 0..1.
    std::vector<std::pair<int, double>> shine_;
    // Swipes on the big box move to the next box.
    bool swiped_ = false;

    // The generator, off the UI thread.
    struct Job {
        int level = 1;
        uint64_t seed = 0;
        bool spare = false;
        std::atomic<bool> done{false}, cancel{false};
        sud::Puzzle out;
        std::thread thread;
    };

    std::unique_ptr<Job> job_;
    std::string spare_[5];
    bool waiting_ = false; // a new game waits for the generator
    int waiting_level_ = 1;
    double spin_ = 0;

    bool generating() const { return job_ != nullptr; }

    void stop_worker() {
        if (job_) {
            job_->cancel = true;
        }
        if (job_ && job_->thread.joinable()) {
            job_->thread.join();
        }
        job_.reset();
    }

    void run_job(int lvl, bool spare) {
        stop_worker();
        job_ = std::make_unique<Job>();
        job_->level = lvl;
        job_->seed = h.new_seed() * 2654435761u + uint64_t(lvl);
        job_->spare = spare;
        Job* j = job_.get();
        j->thread = std::thread([j] {
            j->out = sud::generate(j->level, j->seed, &j->cancel);
            j->done = true;
        });
    }

    void poll_worker() {
        if (!job_) {
            return;
        }
        if (!job_->done) {
            h.wake_in(40);
            return;
        }
        job_->thread.join();
        const sud::Puzzle p = job_->out;
        const int lvl = job_->level;
        const bool spare = job_->spare;
        job_.reset();
        if (spare && !(waiting_ && waiting_level_ == lvl)) {
            spare_[lvl] = sud::grid_text(p.given) + sud::grid_text(p.solution);
            h.save_soon();
        } else {
            begin(p, lvl);
        }
        // A new game still waiting for another level; else keep one puzzle of the next level ready.
        if (waiting_) {
            run_job(waiting_level_, false);
        } else if (spare_[next_level].empty()) {
            run_job(next_level, true);
        }
    }

    void start_new(int lvl, bool record_old, bool fresh = false) {
        if (record_old && in_progress()) {
            h.stats(stats_key()).record(false, 0);
        }
        result_ = Result{};
        const std::string sp = fresh ? "" : spare_[lvl];
        sud::Grid g, s;
        if (sp.size() == 162 && sud::grid_from(sp.substr(0, 81), g) && sud::grid_from(sp.substr(81), s)) {
            spare_[lvl].clear();
            sud::Puzzle p;
            p.given = g;
            p.solution = s;
            begin(p, lvl);
            if (!generating()) {
                run_job(lvl, true);
            }
            return;
        }
        waiting_ = true;
        waiting_level_ = lvl;
        if (fresh) { // tests: deterministic and at once
            stop_worker();
            begin(sud::generate(lvl, h.new_seed()), lvl);
            return;
        }
        if (!job_) {
            run_job(lvl, false);
        } else if (job_->level == lvl) {
            job_->spare = false;
        }
        // else: the one running finishes first (as a spare), then poll_worker starts this level.
        h.redraw();
    }

    void begin(const sud::Puzzle& p, int lvl) {
        waiting_ = false;
        given = p.given;
        solution = p.solution;
        value.fill(0);
        notes.fill(0);
        level = lvl;
        mistakes = hints = 0;
        elapsed = 0;
        won = false;
        started_ = false;
        undo_.clear();
        shine_.clear();
        chosen_ = mark_ = 0;
        sel_ = 40;
        restore_result_ = false;
        result_ = Result{};
        h.sfx(Sfx::Deal, .6);
        h.haptic(kit::App::Haptic::Launch);
        h.save_soon();
        h.redraw();
    }

    std::string stats_key() const { return "sud" + std::to_string(level); }

    std::string notes_text() const {
        std::string s;
        for (int i = 0; i < 81; i++) {
            s += (i ? "," : "") + std::to_string(notes[size_t(i)]);
        }
        return s;
    }

    std::string snapshot_text() const { return sud::grid_text(value) + ";" + notes_text(); }

    void snapshot() {
        undo_.push_back(snapshot_text());
        if (undo_.size() > 300) {
            undo_.erase(undo_.begin());
        }
    }

    void undo() {
        if (undo_.empty() || won) {
            h.haptic(kit::App::Haptic::Edge);
            return;
        }
        const auto f = split(undo_.back(), ';');
        undo_.pop_back();
        if (f.size() == 2) {
            sud::grid_from(f[0], value);
            const auto n = split(f[1], ',');
            for (size_t i = 0; i < 81 && i < n.size(); i++) {
                notes[i] = uint16_t(std::atoi(n[i].c_str()));
            }
        }
        mark_ = digit(sel_);
        h.haptic(kit::App::Haptic::Back);
        h.sfx(Sfx::Pencil, .5);
        h.save_soon();
        h.redraw();
    }

    void tick(double played) {
        if (!started_ || won || !has_game()) {
            return;
        }
        const int before = int(elapsed);
        elapsed += played;
        if (int(elapsed) != before) {
            h.redraw(Screen::Top);
        }
        h.wake_in(1000 - int(std::fmod(elapsed, 1.0) * 1000) + 5);
    }

    bool solved() const {
        for (int i = 0; i < 81; i++) {
            if (digit(i) != solution[size_t(i)]) {
                return false;
            }
        }
        return true;
    }

    bool unit_done(int u) const {
        for (int i : sud::tables().unit[u]) {
            if (digit(i) != solution[size_t(i)]) {
                return false;
            }
        }
        return true;
    }

    // The digit lit on the board.
    int lit_digit() const { return mark_ ? mark_ : chosen_; }

    // The cursor lights the digit it stands on; the chosen one stays, so it can be carried across the grid.
    void select(int i) {
        i = std::clamp(i, 0, 80);
        mark_ = digit(i);
        if (i == sel_) {
            h.redraw();
            return;
        }
        sel_ = i;
        h.haptic(kit::App::Haptic::Tick);
        h.redraw();
    }

    // A digit on the selected cell: placed, or a pencil mark toggled; the same digit again takes it away.
    void put(int d) {
        if (d < 1 || d > 9 || won) {
            return;
        }
        chosen_ = d;
        mark_ = 0;
        const int i = sel_;
        if (given[size_t(i)]) {
            h.haptic(kit::App::Haptic::Edge);
            h.redraw();
            return;
        }
        snapshot();
        started_ = true;
        if (pencil_) {
            if (value[size_t(i)]) {
                undo_.pop_back();
                h.haptic(kit::App::Haptic::Edge);
                return;
            }
            notes[size_t(i)] ^= uint16_t(1u << d);
            h.sfx(Sfx::Pencil, .5);
            h.haptic(kit::App::Haptic::Tick);
            h.save_soon();
            h.redraw();
            return;
        }
        if (value[size_t(i)] == d) {
            value[size_t(i)] = 0;
            h.haptic(kit::App::Haptic::Back);
            h.save_soon();
            h.redraw();
            return;
        }
        std::vector<bool> before(27);
        for (int u = 0; u < 27; u++) {
            before[size_t(u)] = unit_done(u);
        }
        value[size_t(i)] = uint8_t(d);
        notes[size_t(i)] = 0;
        if (d != solution[size_t(i)]) {
            mistakes++;
            h.haptic(kit::App::Haptic::Error);
            h.sfx(Sfx::Error, .5);
        } else {
            // The digit's pencil marks go from the cells that see it.
            for (int p : sud::tables().peers[i]) {
                notes[size_t(p)] &= uint16_t(~(1u << d));
            }
            h.haptic(kit::App::Haptic::Key);
            h.sfx(Sfx::Place, .55);
            std::vector<int> finished;
            for (int k = 0; k < 3; k++) {
                const int u = sud::tables().of[i][k];
                if (!before[size_t(u)] && unit_done(u)) {
                    finished.push_back(u);
                }
            }
            if (!finished.empty()) {
                celebrate(i, finished);
            }
        }
        if (solved()) {
            win();
        }
        h.save_soon();
        h.redraw();
    }

    // The finishing digit flies up to its place on the grid above, then its units shine there.
    void celebrate(int i, const std::vector<int>& units) {
        h.sfx(Sfx::Line, .6);
        if (!h.animations()) {
            return;
        }
        const int k = (i / 9 % 3) * 3 + i % 3;
        kit::Flight f;
        f.from_screen = Screen::Bottom;
        f.from = big_cell(k);
        f.to_screen = Screen::Top;
        f.to = top_cell(i);
        f.arc = -24;
        f.seconds = .34;
        const int d = value[size_t(i)];
        hidden_cell_ = i;
        f.draw = [this, d](Canvas& c, const Box& at, double) {
            const auto& l = h.look();
            c.rounded_rect(at.x + 2, at.y + 2, at.w - 4, at.h - 4, 10, l.accent);
            const int size = at.h > 80 ? 36 : 28;
            kit::text(c, h.font(), at.x + at.w / 2, h.font().centred(size, at.y + at.h / 2), std::to_string(d), size,
                      l.on_accent, 0);
        };
        f.landed = [this, units] {
            hidden_cell_ = -1;
            for (int u : units) {
                shine_.push_back({u, 0.0});
            }
            h.haptic(kit::App::Haptic::Favourite);
            h.redraw(Screen::Top);
        };
        h.fly(f);
    }

    void animate_shine(double dt) {
        if (shine_.empty()) {
            return;
        }
        for (auto& s : shine_) {
            s.second += dt / .9;
        }
        shine_.erase(std::remove_if(shine_.begin(), shine_.end(), [](const auto& s) { return s.second >= 1; }),
                     shine_.end());
        h.animate();
        h.redraw(Screen::Top);
    }

    void win() {
        won = true;
        h.stats(stats_key()).record(true, elapsed);
        h.sfx(Sfx::Win);
        h.haptic(kit::App::Haptic::Notify);
        if (h.animations()) {
            for (int u = 0; u < 27; u++) {
                shine_.push_back({u, -(u % 9) * .08});
            }
        }
        show_result(true);
    }

    void show_result(bool animate) {
        const Stats& st = h.stats(stats_key());
        result_.shown = true;
        result_.won = true;
        result_.focus = 0;
        result_.title = h.tr("Solved!");
        result_.lines = {{h.tr("Time"), clock_text(elapsed)},
                         {h.tr("Mistakes"), std::to_string(mistakes)},
                         {h.tr("Best time"), st.best > 0 ? clock_text(st.best) : "–"},
                         {h.tr("Streak"), std::to_string(st.streak)}};
        appear_ = animate && h.animations() ? 0 : 1;
        h.redraw();
    }

    void erase() {
        const int i = sel_;
        if (given[size_t(i)] || (!value[size_t(i)] && !notes[size_t(i)]) || won) {
            h.haptic(kit::App::Haptic::Edge);
            return;
        }
        snapshot();
        value[size_t(i)] = 0;
        notes[size_t(i)] = 0;
        mark_ = 0;
        h.haptic(kit::App::Haptic::Back);
        h.sfx(Sfx::Pencil, .4);
        h.save_soon();
        h.redraw();
    }

    // A hint: a cell a person could fill next (a single, if there is one), filled and selected.
    void hint() {
        if (won) {
            return;
        }
        sud::Grid now{};
        for (int i = 0; i < 81; i++) {
            now[size_t(i)] = wrong(i) ? 0 : uint8_t(digit(i));
        }
        sud::Logic L;
        L.init(now);
        int at = -1;
        for (int i = 0; i < 81 && at < 0; i++) {
            if (!now[size_t(i)] && sud::popcount(L.cand[i]) == 1) {
                at = i;
            }
        }
        if (at < 0) {
            int best = 10;
            for (int i = 0; i < 81; i++) {
                if (!now[size_t(i)] && sud::popcount(L.cand[i]) < best) {
                    best = sud::popcount(L.cand[i]), at = i;
                }
            }
        }
        // A wrong digit is put right first.
        for (int i = 0; i < 81; i++) {
            if (wrong(i)) {
                at = i;
            }
        }
        if (at < 0) {
            return;
        }
        hints++;
        const bool was_pencil = pencil_;
        pencil_ = false;
        sel_ = at;
        if (value[size_t(at)]) {
            value[size_t(at)] = 0;
        }
        put(solution[size_t(at)]);
        pencil_ = was_pencil;
        h.haptic(kit::App::Haptic::Notify);
    }

    // ---- input -----------------------------------------------------------------------------------------------
    void buttons(const kit::Input& in) {
        if (!in.buttons_used) {
            return;
        }
        show_focus_ = true;
        int r = sel_ / 9, c = sel_ % 9;
        if (in.pressed(Button::Up)) {
            r = (r + 8) % 9;
        }
        if (in.pressed(Button::Down)) {
            r = (r + 1) % 9;
        }
        if (in.pressed(Button::Left)) {
            c = (c + 8) % 9;
        }
        if (in.pressed(Button::Right)) {
            c = (c + 1) % 9;
        }
        if (r * 9 + c != sel_) {
            select(r * 9 + c);
        }
        if (in.pressed(Button::L) || in.pressed(Button::R)) {
            const int d = in.pressed(Button::L) ? -1 : 1;
            mark_ = 0;
            chosen_ = chosen_ ? (chosen_ - 1 + d + 9) % 9 + 1 : (d > 0 ? 1 : 9);
            h.haptic(kit::App::Haptic::Detent);
            h.redraw();
        }
        if (in.pressed(Button::A)) {
            if (digit(sel_) && !wrong(sel_)) { // a right digit is picked up, never wiped (B does that)
                chosen_ = digit(sel_);
                mark_ = 0;
                h.haptic(kit::App::Haptic::Select);
                h.redraw();
            } else if (chosen_) {
                press_key_ = chosen_, press_ = 1;
                put(chosen_);
            } else {
                h.haptic(kit::App::Haptic::Edge);
            }
        }
        if (in.pressed(Button::B)) {
            erase();
        }
        if (in.pressed(Button::X)) {
            pencil_ = !pencil_;
            h.haptic(kit::App::Haptic::Select);
            h.redraw();
        }
        if (in.pressed(Button::Y)) {
            undo();
        }
        if (in.pressed(Button::Select)) {
            hint();
        }
    }

    void touch(const kit::Input& in) {
        const auto& t = in.touch;
        if (t.began) {
            show_focus_ = false;
            swiped_ = false;
            press_key_ = -1;
            for (int d = 1; d <= 9; d++) {
                if (key_box(d).contains(t.x, t.y)) {
                    press_key_ = d, press_ = 1;
                }
            }
            for (int k = 0; k < 5; k++) {
                if (tool_box(k).contains(t.x, t.y)) {
                    press_key_ = 10 + k, press_ = 1;
                }
            }
            h.redraw(Screen::Bottom);
        }
        // A swipe across the big box goes to the box beside it.
        const Box big{bx, by, BC * 3, BC * 3};
        if (t.down && t.moved && !swiped_ && big.contains(t.start_x, t.start_y)) {
            const int dx = t.x - t.start_x, dy = t.y - t.start_y;
            if (std::max(std::abs(dx), std::abs(dy)) > 70) {
                swiped_ = true;
                int b = sud::box_of(sel_);
                const int br = b / 3, bc = b % 3;
                if (std::abs(dx) > std::abs(dy)) {
                    b = br * 3 + std::clamp(bc - (dx > 0 ? 1 : -1), 0, 2);
                } else {
                    b = std::clamp(br - (dy > 0 ? 1 : -1), 0, 2) * 3 + bc;
                }
                go_box(b);
            }
        }
        if (!t.tap()) {
            return;
        }
        for (int k = 0; k < 9; k++) {
            if (big_cell(k).contains(t.x, t.y)) {
                return select(box_cell(k));
            }
        }
        for (int d = 1; d <= 9; d++) {
            if (key_box(d).contains(t.x, t.y)) {
                return put(d);
            }
        }
        for (int b = 0; b < 9; b++) {
            if (map_cell(b).contains(t.x, t.y)) {
                return go_box(b);
            }
        }
        if (tool_box(0).contains(t.x, t.y)) {
            pencil_ = !pencil_;
            h.haptic(kit::App::Haptic::Select);
            h.redraw();
        }
        if (tool_box(1).contains(t.x, t.y)) {
            erase();
        }
        if (tool_box(2).contains(t.x, t.y)) {
            undo();
        }
        if (tool_box(3).contains(t.x, t.y)) {
            hint();
        }
        if (tool_box(4).contains(t.x, t.y)) {
            open_menu();
        }
    }

    void go_box(int b) {
        const int k = (sel_ / 9 % 3) * 3 + sel_ % 3; // the same place in the other box
        const int i = (b / 3 * 3 + k / 3) * 9 + b % 3 * 3 + k % 3;
        if (sud::box_of(i) == sud::box_of(sel_)) {
            h.haptic(kit::App::Haptic::Edge);
            return;
        }
        select(i);
        h.sfx(Sfx::Tap, .4);
    }

    void top_touch(const kit::Input& in) {
        if (!in.top_touch.tap()) {
            return;
        }
        for (int i = 0; i < 81; i++) {
            if (top_cell(i).contains(in.top_touch.x, in.top_touch.y)) {
                show_focus_ = false;
                select(i);
            }
        }
    }

    double lift(int i) const {
        double v = 0;
        for (const auto& [u, t] : shine_) {
            if (t <= 0) {
                continue;
            }
            const auto& of = sud::tables().of[i];
            if (of[0] == u || of[1] == u || of[2] == u) {
                v = std::max(v, std::sin(M_PI * std::min(1.0, t)));
            }
        }
        return v;
    }

    double shine_at(int i) const { // the bright band's strength over a cell
        double v = 0;
        for (const auto& [u, t] : shine_) {
            if (t <= 0) {
                continue;
            }
            const auto& of = sud::tables().of[i];
            if (of[0] != u && of[1] != u && of[2] != u) {
                continue;
            }
            int pos = 0;
            for (int k = 0; k < 9; k++) {
                if (sud::tables().unit[u][k] == i) {
                    pos = k;
                }
            }
            const double band = t * 13 - 2 - pos;
            v = std::max(v, std::max(0.0, 1 - std::abs(band) / 1.6));
        }
        return v;
    }

    void draw_notes(Canvas& c, const Box& b, uint16_t m, int size) const;
};

inline void SudokuView::draw_notes(Canvas& c, const Box& b, uint16_t m, int size) const {
    const auto& l = h.look();
    for (int d = 1; d <= 9; d++) {
        if (!(m & (1u << d))) {
            continue;
        }
        const int cx = b.x + b.w * (2 * ((d - 1) % 3) + 1) / 6, cy = b.y + b.h * (2 * ((d - 1) / 3) + 1) / 6;
        const bool lit = d == lit_digit();
        if (lit) {
            play::disc(c, cx, cy, size * 2 / 3, l.accent, 90);
        }
        kit::text(c, h.font(), cx, h.font().centred(size, cy), std::to_string(d), size, lit ? l.ink : l.muted, 0);
    }
}

inline void SudokuView::draw_top(Canvas& c) {
    const auto& l = h.look();
    c.fill(l.background);
    if (!has_game()) {
        kit::text(c, h.font(), 320, 240, h.tr("Making a puzzle…"), 24, l.muted, 0);
        return;
    }
    const Rgb red = hex(0xD63B42);
    const Box grid{tx - 4, ty - 4, 9 * TC + 8 + 8, 9 * TC + 8 + 8};
    play::soft_round(c, grid.x, grid.y + 4, grid.w, grid.h, 12, l.shadow(), l.dark ? 90 : 30);
    c.rounded_rect(grid.x, grid.y, grid.w, grid.h, 12, l.dark ? l.line : play::mix(l.line, l.ink, 60));
    const int sb = sud::box_of(sel_);
    const Rgb paper = l.dark ? l.panel : hex(0xFFFDF8);
    const Rgb seen = play::mix(paper, l.accent, l.dark ? 40 : 30);
    // Cells, the lifted ones last so their shadows fall on the others.
    std::vector<int> order;
    for (int i = 0; i < 81; i++) {
        if (lift(i) <= 0) {
            order.push_back(i);
        }
    }
    for (int i = 0; i < 81; i++) {
        if (lift(i) > 0) {
            order.push_back(i);
        }
    }
    for (int i : order) {
        Box b = top_cell(i);
        const double up = lift(i);
        Rgb ground = paper;
        if (i / 9 == sel_ / 9 || i % 9 == sel_ % 9 || sud::box_of(i) == sb) {
            ground = seen;
        }
        const int d = i == hidden_cell_ ? 0 : digit(i);
        const bool lit = d && d == lit_digit() && !wrong(i);
        if (lit) {
            ground = play::mix(paper, l.accent, 150);
        }
        if (up > 0) {
            const int dy = int(std::lround(up * 6));
            play::soft_round(c, b.x, b.y + 4, b.w, b.h, 6, l.shadow(), int(90 * up));
            b.y -= dy;
            ground = play::mix(ground, l.accent, int(60 * up));
        }
        c.fill_rect(b.x + 1, b.y + 1, b.w - 2, b.h - 2, ground);
        const double sh = shine_at(i);
        if (sh > 0) {
            c.fill_rect(b.x + 1, b.y + 1, b.w - 2, b.h - 2, Rgb{255, 255, 255}, int(150 * sh));
        }
        if (i == sel_) {
            c.rounded_rect(b.x + 1, b.y + 1, b.w - 2, b.h - 2, 6, l.accent);
            c.rounded_rect(b.x + 4, b.y + 4, b.w - 8, b.h - 8, 4, ground);
        }
        if (d) {
            const Rgb ink = given[size_t(i)] ? (lit ? l.on_accent : (l.dark ? l.ink : hex(0x23262E)))
                            : wrong(i)       ? red
                            : lit            ? l.on_accent
                                             : play::mix(l.accent, l.ink, l.dark ? 60 : 110);
            kit::text(c, h.font(), b.x + b.w / 2, h.font().centred(28, b.y + b.h / 2), std::to_string(d), 28, ink, 0);
        } else if (notes[size_t(i)]) {
            for (int n = 1; n <= 9; n++) {
                if (!(notes[size_t(i)] & (1u << n))) {
                    continue;
                }
                const int cx = b.x + 3 + (b.w - 6) * (2 * ((n - 1) % 3) + 1) / 6;
                const int cy = b.y + 3 + (b.h - 6) * (2 * ((n - 1) / 3) + 1) / 6;
                if (n == lit_digit()) {
                    play::disc(c, cx, cy, 6, l.accent);
                } else {
                    play::disc(c, cx, cy, 3, l.muted);
                }
            }
        }
    }
    // The box below, outlined.
    {
        const Box a = top_cell((sb / 3 * 3) * 9 + sb % 3 * 3);
        const int w = 3 * TC + 4; // a box and its border
        c.rounded_rect(a.x - 3, a.y - 3, w + 2, 3, 1, l.accent);
        c.rounded_rect(a.x - 3, a.y + w - 2, w + 2, 3, 1, l.accent);
        c.rounded_rect(a.x - 3, a.y - 3, 3, w + 2, 1, l.accent);
        c.rounded_rect(a.x + w - 2, a.y - 3, 3, w + 2, 1, l.accent);
    }
    // The rail: level, time, mistakes, hints, the digits still to place.
    const int rx = 456, rw = 164;
    play::chip(c, l, h.font(), rx, 34, h.tr(level_name(level)), true);
    kit::text(c, h.font(), rx, 98, clock_text(elapsed), 36, l.ink);
    kit::text(c, h.font(), rx, 136, h.trf("Mistakes: {0}", {std::to_string(mistakes)}), 20, mistakes ? red : l.muted);
    kit::text(c, h.font(), rx, 164, h.trf("Hints: {0}", {std::to_string(hints)}), 20, l.muted);
    for (int d = 1; d <= 9; d++) {
        const int x = rx + (d - 1) % 3 * 54, y = 196 + (d - 1) / 3 * 58;
        const int left = 9 - placed(d);
        const bool lit = d == chosen_;
        c.rounded_rect(x, y, 48, 50, 10, lit ? l.accent : l.panel, left ? 255 : 120);
        kit::text(c, h.font(), x + 24, y + 30, std::to_string(d), 24, lit ? l.on_accent : left ? l.ink : l.line, 0);
        if (left) {
            kit::text(c, h.font(), x + 24, y + 46, std::to_string(left), 16, lit ? l.on_accent : l.muted, 0);
        }
    }
    if (pencil_) {
        play::chip(c, l, h.font(), rx, 384, h.tr("Pencil"), true);
    }
    (void)rw;
    std::vector<kit::Hint> hints_row;
    if (menu_.open || result_.shown) {
        hints_row = {{"A", h.tr("Choose")}, {"B", h.tr("Back")}};
    } else {
        hints_row = {{"A", h.tr("Place")},
                     {"L R", h.tr("Digit")},
                     {"B", h.tr("Erase")},
                     {"X", h.tr("Pencil")},
                     {"Y", h.tr("Undo")}};
    }
    kit::key_hints(c, l, h.font(), 320, 464, hints_row, 0, 16);
}

inline void SudokuView::draw_bottom(Canvas& c) {
    const auto& l = h.look();
    play::backdrop(c, l);
    if (!has_game() || waiting_) {
        spin_ += .12;
        const int cx = 320, cy = 220;
        for (int k = 0; k < 8; k++) {
            const double a = spin_ + k * M_PI / 4;
            play::disc(c, int(cx + std::cos(a) * 30), int(cy + std::sin(a) * 30), 6, l.accent, 40 + k * 26);
        }
        kit::text(c, h.font(), 320, 300, h.tr("Making a puzzle…"), 24, l.muted, 0);
        return;
    }
    const Rgb red = hex(0xD63B42);
    const Rgb paper = l.dark ? l.panel : hex(0xFFFDF8);
    // The big box.
    play::soft_round(c, bx - 4, by, BC * 3 + 8, BC * 3 + 8, 16, l.shadow(), l.dark ? 90 : 30);
    c.rounded_rect(bx - 4, by - 4, BC * 3 + 8, BC * 3 + 8, 16, l.dark ? l.line : play::mix(l.line, l.ink, 60));
    for (int k = 0; k < 9; k++) {
        const int i = box_cell(k);
        const Box b = big_cell(k);
        const int d = digit(i);
        const bool lit = d && d == lit_digit() && !wrong(i);
        Rgb ground = lit ? play::mix(paper, l.accent, 150) : paper;
        c.fill_rect(b.x + 1, b.y + 1, b.w - 2, b.h - 2, ground);
        if (i == sel_) {
            c.rounded_rect(b.x + 2, b.y + 2, b.w - 4, b.h - 4, 10, l.accent);
            c.rounded_rect(b.x + 7, b.y + 7, b.w - 14, b.h - 14, 6, ground);
        }
        if (d) {
            const Rgb ink = given[size_t(i)] ? (lit ? l.on_accent : (l.dark ? l.ink : hex(0x23262E)))
                            : wrong(i)       ? red
                            : lit            ? l.on_accent
                                             : play::mix(l.accent, l.ink, l.dark ? 60 : 110);
            kit::text(c, h.font(), b.x + b.w / 2, h.font().centred(36, b.y + b.h / 2), std::to_string(d), 36, ink, 0);
            if (given[size_t(i)]) {
                c.fill_rect(b.x + b.w / 2 - 12, b.y + b.h - 18, 24, 3, l.line);
            }
        } else {
            draw_notes(c, {b.x + 4, b.y + 4, b.w - 8, b.h - 8}, notes[size_t(i)], 20);
        }
    }
    // The digit pad.
    for (int d = 1; d <= 9; d++) {
        const Box b = key_box(d);
        const bool lit = d == chosen_, done = placed(d) >= 9;
        const double p = press_key_ == d ? press_ : 0;
        const Rgb fill = lit ? l.accent : l.panel;
        play::raised(c, l, b.x, b.y, b.w, b.h, 14, fill, p);
        const Rgb ink = lit ? l.on_accent : done ? l.line : play::Look::ink_on(fill);
        const int dy = int(std::lround(2 * p));
        if (pencil_) {
            // The digit set small where its pencil mark would sit.
            const int cx = b.x + b.w * (2 * ((d - 1) % 3) + 1) / 6, cy = b.y + b.h * (2 * ((d - 1) / 3) + 1) / 6;
            kit::text(c, h.font(), cx, h.font().centred(24, cy + dy), std::to_string(d), 24, ink, 0);
        } else {
            kit::text(c, h.font(), b.x + b.w / 2, h.font().centred(36, b.y + b.h / 2 + dy), std::to_string(d), 36, ink,
                      0);
        }
    }
    // The map of the nine boxes.
    {
        const int sb = sud::box_of(sel_);
        for (int b = 0; b < 9; b++) {
            const Box m = map_cell(b);
            bool full = true;
            for (int i : sud::tables().unit[18 + b]) {
                full &= digit(i) == solution[size_t(i)];
            }
            c.rounded_rect(m.x, m.y, m.w, m.h, 8,
                           b == sb ? l.accent
                           : full  ? play::mix(l.panel, l.accent, 80)
                                   : l.panel);
            for (int k = 0; k < 9; k++) {
                const int i = (b / 3 * 3 + k / 3) * 9 + b % 3 * 3 + k % 3;
                const Rgb dot = b == sb ? l.on_accent : l.muted;
                if (digit(i)) {
                    c.fill_rect(m.x + 8 + k % 3 * 10, m.y + 8 + k / 3 * 10, 6, 6, dot, i == sel_ ? 255 : 150);
                } else if (i == sel_) {
                    c.rounded_rect(m.x + 7 + k % 3 * 10, m.y + 7 + k / 3 * 10, 8, 8, 2, dot);
                }
            }
        }
    }
    // The tools.
    const Glyph g[5] = {Glyph::Pencil, Glyph::Erase, Glyph::Undo, Glyph::Hint, Glyph::Menu};
    const char* words[5] = {"Pencil", "Erase", "Undo", "Hint", "Menu"};
    for (int k = 0; k < 5; k++) {
        tool_button(c, h, tool_box(k), g[k], h.tr(words[k]), k == 0 && pencil_, false,
                    press_key_ == 10 + k ? press_ : 0, k != 2 || !undo_.empty());
    }
    if (show_focus_ && chosen_) {
        const Box b = key_box(chosen_);
        c.rounded_rect(b.x - 4, b.y - 4, b.w + 8, 4, 2, l.accent);
    }
    menu_.draw(c, h);
    result_.draw(c, h, kit::ease_out(appear_));
}

} // namespace puzzles
