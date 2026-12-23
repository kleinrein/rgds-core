// SPDX-License-Identifier: GPL-3.0-or-later
// Picture logic (nonograms). The top panel is the picture as it appears: your filled cells, the lines you have
// solved drawn firm, the part the lower panel shows outlined, and once the puzzle is solved the picture in its
// colours with its name. The bottom panel is a zoomed part of the grid with its row and column clues: fill and cross
// tools, drag along a line to fill it, drag the clues to move around. A solved line rises across the hinge into the
// picture above.
//
// The 33 puzzles are our own pixel art (5x5 to 15x15), each solvable line by line alone with exactly one answer:
// nono::line_solvable checks that in the self-test, and tests/test_puzzles.py checks it again with its own solver.
#pragma once
#include "common.hpp"

#include <array>
#include <string>
#include <vector>

namespace puzzles {

namespace nono {

struct Def {
    const char* name;
    int w, h;
    const char* palette; // "Re0474c G3fa35e": a letter and its colour
    const char* cells;   // h rows of w: '.' empty, a palette letter filled
};

// clang-format off
inline const std::vector<Def>& defs() {
    static const std::vector<Def> d = {
    {"Heart", 5, 5, "Re0474c",
     ".R.R."
     "RRRRR"
     "RRRRR"
     ".RRR."
     "..R.."},
    {"Tree", 5, 5, "G3fa35e N8a5a3c",
     "..G.."
     ".GGG."
     "GGGGG"
     "..N.."
     ".NNN."},
    {"House", 5, 5, "Re0474c Yf2ce3a",
     "..R.."
     ".RRR."
     "RRRRR"
     ".Y.Y."
     ".YYY."},
    {"Mushroom", 5, 5, "Re0474c Wf4f1ea",
     ".RRR."
     "RWRWR"
     "RRRRR"
     "..W.."
     ".WWW."},
    {"Sailboat", 5, 5, "N8a5a3c Wf4f1ea",
     "..N.."
     ".WNW."
     "WWNWW"
     "NNNNN"
     ".NNN."},
    {"Key", 5, 5, "Yf2ce3a",
     "YYY.."
     "Y.Y.."
     "YYYYY"
     "...Y."
     "...YY"},
    {"Apple", 8, 8, "G3fa35e N8a5a3c Re0474c",
     "....N..."
     "..GGN..."
     ".RR.RRR."
     "RRRRRRRR"
     "RRRRRRRR"
     "RRRRRRRR"
     ".RRRRRR."
     "..RR.RR."},
    {"Ghost", 8, 8, "Wf4f1ea",
     "..WWWW.."
     ".WWWWWW."
     "WW.WW.WW"
     "WW.WW.WW"
     "WWWWWWWW"
     "WWWWWWWW"
     "WWWWWWWW"
     "W.WW.WW."},
    {"Music note", 8, 8, "U8a5cf2",
     "...UUUUU"
     "...UUUUU"
     "...U...U"
     "...U...U"
     "...U...U"
     ".UUU.UUU"
     "UUUUUUUU"
     ".UU..UU."},
    {"Cup", 8, 8, "T35b8c4 Wf4f1ea",
     ".W..W..."
     "..W..W.."
     "TTTTTT.."
     "TTTTTTTT"
     "TTTTTT.T"
     "TTTTTTTT"
     ".TTTT..."
     "TTTTTTT."},
    {"Cat", 10, 10, "K2a2d36",
     ".K......K."
     ".KK....KK."
     ".KKKKKKKK."
     ".K.KKKK.K."
     ".KKKKKKKK."
     ".KKK..KKK."
     "..KKKKKK.."
     "...KKKK..."
     "..KKKKKKK."
     ".KKKKKKKKK"},
    {"Fish", 10, 10, "Of29a2e",
     ".........."
     "....OOO..."
     "..OOOOOO.O"
     ".OO.OOOOOO"
     ".OOOOOOOOO"
     "..OOOOOO.O"
     "....OOO..."
     ".....O...."
     ".........."
     ".........."},
    {"Umbrella", 10, 10, "N8a5a3c Re0474c",
     "....RR...."
     "..RRRRRR.."
     ".RRRRRRRR."
     "RRRRRRRRRR"
     "R.R.NR.R.R"
     "....N....."
     "....N....."
     "....N....."
     ".N..N....."
     "..NN......"},
    {"Rocket", 10, 10, "B3a7be6 Of29a2e Re0474c Wf4f1ea",
     "....RR...."
     "...RRRR..."
     "...WWWW..."
     "...WBBW..."
     "...WBBW..."
     "...WWWW..."
     "..RWWWWR.."
     ".RRWWWWRR."
     ".RR.OO.RR."
     "....OO...."},
    {"Snail", 10, 10, "Of29a2e Yf2ce3a",
     "...OOOO..."
     "..OO..OO.."
     ".OO.OO.OO."
     ".O.O.OO.O."
     ".O.O...OO."
     ".OO.OOOO.."
     "..OO.....Y"
     "...OOOOY.Y"
     "YYYYYYYYYY"
     ".YYYYYYYY."},
    {"Crown", 10, 10, "Re0474c Yf2ce3a",
     ".........."
     "Y...YY...Y"
     "YY..YY..YY"
     "YYY.YY.YYY"
     "YYYYYYYYYY"
     "YRYYRRYYRY"
     "YYYYYYYYYY"
     "YYYYYYYYYY"
     ".........."
     ".........."},
    {"Anchor", 10, 10, "B3a7be6",
     "....BB...."
     "...B..B..."
     "....BB...."
     "..BBBBBB.."
     "....BB...."
     "....BB...."
     "B...BB...B"
     "BB..BB..BB"
     ".BB.BB.BB."
     "..BBBBBB.."},
    {"Duck", 10, 10, "B3a7be6 K2a2d36 Of29a2e Yf2ce3a",
     "...YYY...."
     "..YYYYY..."
     "..YK.YYOO."
     "..YYYYYOOO"
     "...YYY...."
     ".YYYYYYYY."
     "YYYYYYYYYY"
     "YYYYYYYYY."
     ".YYYYYYYY."
     "..BBBBBB.."},
    {"Turtle", 12, 12, "G3fa35e N8a5a3c",
     "............"
     "....NNNN...."
     "...NNGGNN..."
     "..NGGNNGGN.."
     ".NNGGNNGGNN."
     ".NGGNNNNGGNG"
     "GNNNGGGGNNNG"
     ".NGGNNNNGGN."
     ".NNNNNNNNNN."
     "..GG....GG.."
     "..GG....GG.."
     "............"},
    {"Owl", 12, 12, "N8a5a3c Of29a2e Wf4f1ea",
     "NN........NN"
     "NNN......NNN"
     ".NNNNNNNNNN."
     "NWWWNNNNWWWN"
     "NW.WNNNNW.WN"
     "NWWWNOONWWWN"
     "NNNNNOONNNNN"
     "NNWWWWWWWWNN"
     "NNWWNWWNWWNN"
     "NNWWWWWWWWNN"
     ".NNNNNNNNNN."
     "...OO..OO..."},
    {"Cactus", 12, 12, "G3fa35e Of29a2e Pe88fb2",
     ".....PP....."
     "....GGGG...."
     "....GGGG...."
     ".GG.GGGG...."
     ".GG.GGGG.GG."
     ".GG.GGGG.GG."
     ".GGGGGGG.GG."
     "..GGGGGGGGG."
     "....GGGGGG.."
     "....GGGG...."
     "..OOOOOOOO.."
     "...OOOOOO..."},
    {"Rabbit", 12, 12, "Pe88fb2 Wf4f1ea",
     "..WW....WW.."
     "..WPW..WPW.."
     "..WPW..WPW.."
     "..WPW..WPW.."
     "...WWWWWW..."
     "..WWWWWWWW.."
     ".WW.WWWW.WW."
     ".WWWWPPWWWW."
     ".WWWWWWWWWW."
     "..WWWWWWWW.."
     "...WW..WW..."
     "............"},
    {"Car", 12, 12, "B3a7be6 K2a2d36 Re0474c",
     "............"
     "............"
     "....RRRRR..."
     "...RBBRBBR.."
     "..RRBBRBBRR."
     "RRRRRRRRRRRR"
     "RRRRRRRRRRRR"
     "RRRRRRRRRRRR"
     ".RKKRRRRKKR."
     "..KK....KK.."
     "............"
     "............"},
    {"Lighthouse", 12, 12, "B3a7be6 Re0474c Wf4f1ea Yf2ce3a",
     ".....RR....."
     "....RRRR...."
     "YYY.YYYY.YYY"
     "....YYYY...."
     "....RRRR...."
     "....WWWW...."
     "....RRRR...."
     "...WWWWWW..."
     "...RRRRRR..."
     "...WWWWWW..."
     "..RRRRRRRR.."
     "BBBBBBBBBBBB"},
    {"Handheld", 15, 15, "B3a7be6 K2a2d36 Re0474c Sa7b0bd",
     ".SSSSSSSSSSSSS."
     ".S...........S."
     ".S.BBBBBBBBB.S."
     ".S.BBBBBBBBB.S."
     ".S.BBBBBBBBB.S."
     ".S...........S."
     ".SSSSSSSSSSSSS."
     "..............."
     ".SSSSSSSSSSSSS."
     ".S.K.......R.S."
     ".SKKK.BBB.R.RS."
     ".S.K..BBB..R.S."
     ".S....BBB....S."
     ".S...........S."
     ".SSSSSSSSSSSSS."},
    {"Whale", 15, 15, "B3a7be6 T35b8c4 Wf4f1ea",
     ".........T.T..."
     "..........T...."
     "..........T...."
     "....BBBBBBB...."
     "..BBBBBBBBBBB.."
     ".BBBBBBBBBBBBB."
     "BB.BBBBBBBBBBBB"
     "BBBBBBBBBBBBBBB"
     "BWWBBBBBBBBBBBB"
     ".WWWWWBBBBBBBBB"
     "..WWWWWWWBBBB.B"
     "...WWWWWWWBB..B"
     ".....WWWWB...BB"
     "..........BBBB."
     "..............."},
    {"Castle", 15, 15, "N8a5a3c Re0474c Sa7b0bd",
     "......R........"
     "......RR......."
     "......R........"
     "S.S.S.S.S.S.S.S"
     "SSSSSSSSSSSSSSS"
     ".SSSSSSSSSSSSS."
     ".SS.SSSSSSS.SS."
     ".SS.SSSSSSS.SS."
     ".SSSSSSSSSSSSS."
     ".SSSSSNNNSSSSS."
     ".SSSSNNNNNSSSSS"
     ".SSSSNNNNNSSSS."
     ".SSSSNNNNNSSSS."
     ".SSSSNNNNNSSSS."
     "SSSSSNNNNNSSSSS"},
    {"Fox", 15, 15, "K2a2d36 Of29a2e Wf4f1ea",
     "O.............O"
     "OO...........OO"
     "OOO.........OOO"
     "OOOO.......OOOO"
     "OOWOOOOOOOOOWOO"
     "OWWOOOOOOOOOWWO"
     "OOOOOOOOOOOOOOO"
     "OO.KOOOOOOOK.OO"
     "OOOOOOOOOOOOOOO"
     ".WOOOOOOOOOOOW."
     ".WWWOOOOOOOWWW."
     "..WWWWOOOWWWW.."
     "...WWWWKWWWW..."
     ".....WWWWW....."
     ".......W......."},
    {"Butterfly", 15, 15, "K2a2d36 Of29a2e U8a5cf2 Yf2ce3a",
     "..............."
     ".UUUU.....UUUU."
     "UUUUUU.K.UUUUUU"
     "UUYYUUUKUUUYYUU"
     "UUYYUUUKUUUYYUU"
     "UUUUUUUKUUUUUUU"
     ".UUUUUUKUUUUUU."
     "..UUUUUKUUUUU.."
     "...UUUUKUUUU..."
     "..OOOO.K.OOOO.."
     ".OOYOO.K.OOYOO."
     ".OOOO..K..OOOO."
     "..OO...K...OO.."
     "..............."
     "..............."},
    {"Penguin", 15, 15, "K2a2d36 Of29a2e Wf4f1ea",
     ".....KKKKK....."
     "....KKKKKKK...."
     "...KKWWKWWKK..."
     "...KKWKKKWKK..."
     "...KKWWOWWKK..."
     "...KKWOOOWKK..."
     "..KKWWWWWWWKK.."
     ".KKKWWWWWWWKKK."
     "KKKWWWWWWWWWKKK"
     "KK.WWWWWWWWW.KK"
     "...WWWWWWWWW..."
     "...KWWWWWWWK..."
     "....KWWWWWK...."
     "...OOOK.KOOO..."
     "..............."},
    {"Teapot", 15, 15, "T35b8c4 Wf4f1ea",
     ".......T......."
     "......TTT......"
     "....TTTTTTT...."
     "..............."
     "....TTTTTTT...."
     "..TTTTTTTTTTT.."
     "TTTTTWWWWWTTTTT"
     "T.TTTTWWWTTTTT."
     "T.TTTTTTTTTTT.."
     "TTTTTTTTTTTTT.."
     ".TTTTTTTTTTT..."
     "..TTTTTTTTT...."
     "...TTTTTTT....."
     "..TTTTTTTTT...."
     "..............."},
    {"Mountain", 15, 15, "G3fa35e Sa7b0bd Wf4f1ea Yf2ce3a",
     "...........YYY."
     "..........YYYYY"
     "...........YYY."
     "......W........"
     ".....WWW......."
     "....WWWWW......"
     "....SWWSS...W.."
     "...SSSSSSS.WWW."
     "..SSSSSSSSSSSSS"
     "..SSSSSSSSSSSSS"
     ".SSSSSSSSSSSSSS"
     "GGGGGGGGGGGGGGG"
     "GGG.GGG.GGG.GGG"
     "..............."
     "..............."},
    {"Robot", 15, 15, "B3a7be6 Re0474c Sa7b0bd Yf2ce3a",
     ".......R......."
     ".......R......."
     "...SSSSSSSSS..."
     "...S.......S..."
     "...S.BB.BB.S..."
     "...S.BB.BB.S..."
     "...S.......S..."
     "...S..RRR..S..."
     "...SSSSSSSSS..."
     ".....SSSSS....."
     ".SSSSSSSSSSSSS."
     ".S.SSSSSSSSS.S."
     ".S.SSSYYYSSS.S."
     ".S.SSSSSSSSS.S."
     "...SS.....SS..."},

    };
    return d;
}
// clang-format on

inline int count() {
    return int(defs().size());
}

inline bool on(const Def& d, int x, int y) {
    return d.cells[y * d.w + x] != '.';
}

inline Rgb colour(const Def& d, int x, int y) {
    const char ch = d.cells[y * d.w + x];
    for (const char* p = d.palette; *p; p++) {
        if (*p == ch && (p == d.palette || p[-1] == ' ')) {
            return Rgb::hex(uint32_t(std::strtoul(p + 1, nullptr, 16)));
        }
    }
    return Rgb{40, 40, 40};
}

// The runs of filled cells along a line (a clue, from the answer or from the board).
inline std::vector<int> runs(const std::vector<uint8_t>& line) {
    std::vector<int> out;
    int n = 0;
    for (uint8_t v : line) {
        if (v == 1) {
            n++;
        } else if (n) {
            out.push_back(n), n = 0;
        }
    }
    if (n) {
        out.push_back(n);
    }
    return out;
}

inline std::vector<uint8_t> answer_row(const Def& d, int y) {
    std::vector<uint8_t> v;
    for (int x = 0; x < d.w; x++) {
        v.push_back(on(d, x, y) ? 1 : 0);
    }
    return v;
}

inline std::vector<uint8_t> answer_col(const Def& d, int x) {
    std::vector<uint8_t> v;
    for (int y = 0; y < d.h; y++) {
        v.push_back(on(d, x, y) ? 1 : 0);
    }
    return v;
}

inline std::vector<int> row_clue(const Def& d, int y) {
    return runs(answer_row(d, y));
}

inline std::vector<int> col_clue(const Def& d, int x) {
    return runs(answer_col(d, x));
}

// ---- the line solver (the self-test's proof that each puzzle has one answer, found line by line) ---------------

// Every placement of `clue` that agrees with `known` (-1 unknown, 0 empty, 1 filled); the cells all of them agree on
// become known. False on a contradiction.
inline bool solve_line(const std::vector<int>& clue, std::vector<int>& known) {
    const int n = int(known.size()), k = int(clue.size());
    // fit[i][j]: blocks j.. can be placed in cells i..
    std::vector<std::vector<char>> fit(size_t(n + 2), std::vector<char>(size_t(k + 1), 0));
    auto empty_from = [&](int i) {
        for (int t = i; t < n; t++) {
            if (known[size_t(t)] == 1) {
                return false;
            }
        }
        return true;
    };
    for (int i = n + 1; i >= 0; i--) {
        for (int j = k; j >= 0; j--) {
            if (j == k) {
                fit[size_t(i)][size_t(j)] = i >= n || empty_from(i);
                continue;
            }
            bool ok = false;
            if (i < n && known[size_t(i)] != 1 && fit[size_t(i + 1)][size_t(j)]) {
                ok = true;
            }
            const int L = clue[size_t(j)];
            if (!ok && i + L <= n) {
                bool room = true;
                for (int t = i; t < i + L; t++) {
                    room &= known[size_t(t)] != 0;
                }
                if (room) {
                    if (i + L == n) {
                        ok = j + 1 == k;
                    } else {
                        ok = known[size_t(i + L)] != 1 && fit[size_t(i + L + 1)][size_t(j + 1)];
                    }
                }
            }
            fit[size_t(i)][size_t(j)] = ok;
        }
    }
    if (!fit[0][0]) {
        return false;
    }
    std::vector<char> can_fill(size_t(n), 0), can_empty(size_t(n), 0);
    std::vector<std::vector<char>> seen(size_t(n + 2), std::vector<char>(size_t(k + 1), 0));
    std::vector<std::pair<int, int>> stack{{0, 0}};
    while (!stack.empty()) {
        const auto [i, j] = stack.back();
        stack.pop_back();
        if (seen[size_t(i)][size_t(j)]) {
            continue;
        }
        seen[size_t(i)][size_t(j)] = 1;
        if (j == k) {
            for (int t = i; t < n; t++) {
                can_empty[size_t(t)] = 1;
            }
            continue;
        }
        if (i < n && known[size_t(i)] != 1 && fit[size_t(i + 1)][size_t(j)]) {
            can_empty[size_t(i)] = 1;
            stack.push_back({i + 1, j});
        }
        const int L = clue[size_t(j)];
        if (i + L > n) {
            continue;
        }
        bool room = true;
        for (int t = i; t < i + L; t++) {
            room &= known[size_t(t)] != 0;
        }
        if (!room) {
            continue;
        }
        if (i + L == n) {
            if (j + 1 == k) {
                for (int t = i; t < i + L; t++) {
                    can_fill[size_t(t)] = 1;
                }
            }
        } else if (known[size_t(i + L)] != 1 && fit[size_t(i + L + 1)][size_t(j + 1)]) {
            for (int t = i; t < i + L; t++) {
                can_fill[size_t(t)] = 1;
            }
            can_empty[size_t(i + L)] = 1;
            stack.push_back({i + L + 1, j + 1});
        }
    }
    for (int t = 0; t < n; t++) {
        known[size_t(t)] = can_fill[size_t(t)] && can_empty[size_t(t)] ? -1 : can_fill[size_t(t)] ? 1 : 0;
    }
    return true;
}

// Solves the whole puzzle line by line from its clues; true when every cell is decided and matches the picture.
inline bool line_solvable(const Def& d) {
    std::vector<std::vector<int>> g(size_t(d.h), std::vector<int>(size_t(d.w), -1));
    for (bool changed = true; changed;) {
        changed = false;
        for (int y = 0; y < d.h; y++) {
            auto line = g[size_t(y)];
            if (!solve_line(row_clue(d, y), line)) {
                return false;
            }
            if (line != g[size_t(y)]) {
                g[size_t(y)] = line, changed = true;
            }
        }
        for (int x = 0; x < d.w; x++) {
            std::vector<int> line;
            for (int y = 0; y < d.h; y++) {
                line.push_back(g[size_t(y)][size_t(x)]);
            }
            const auto before = line;
            if (!solve_line(col_clue(d, x), line)) {
                return false;
            }
            if (line != before) {
                for (int y = 0; y < d.h; y++) {
                    g[size_t(y)][size_t(x)] = line[size_t(y)];
                }
                changed = true;
            }
        }
    }
    for (int y = 0; y < d.h; y++) {
        for (int x = 0; x < d.w; x++) {
            if (g[size_t(y)][size_t(x)] != (on(d, x, y) ? 1 : 0)) {
                return false;
            }
        }
    }
    return true;
}

// The player's board: 0 unknown, 1 filled, 2 crossed.
struct Board {
    int w = 0, h = 0;
    std::vector<uint8_t> cell;

    void reset(const Def& d) {
        w = d.w, h = d.h;
        cell.assign(size_t(w * h), 0);
    }

    uint8_t at(int x, int y) const { return cell[size_t(y * w + x)]; }

    void set(int x, int y, uint8_t v) { cell[size_t(y * w + x)] = v; }

    std::vector<uint8_t> row(int y) const { return {cell.begin() + y * w, cell.begin() + (y + 1) * w}; }

    std::vector<uint8_t> col(int x) const {
        std::vector<uint8_t> v;
        for (int y = 0; y < h; y++) {
            v.push_back(at(x, y));
        }
        return v;
    }

    bool row_done(const Def& d, int y) const { return runs(row(y)) == row_clue(d, y); }

    bool col_done(const Def& d, int x) const { return runs(col(x)) == col_clue(d, x); }

    bool solved(const Def& d) const {
        for (int y = 0; y < h; y++) {
            if (!row_done(d, y)) {
                return false;
            }
        }
        for (int x = 0; x < w; x++) {
            if (!col_done(d, x)) {
                return false;
            }
        }
        return true;
    }

    std::string text() const {
        std::string s;
        for (uint8_t v : cell) {
            s += char('0' + v);
        }
        return s;
    }

    bool from(const Def& d, const std::string& s) {
        reset(d);
        if (s.size() != cell.size()) {
            return false;
        }
        for (size_t i = 0; i < s.size(); i++) {
            cell[i] = uint8_t(std::clamp(s[i] - '0', 0, 2));
        }
        return true;
    }
};

} // namespace nono

// ---------------------------------------------------------------------------------------------------------------

class NonogramView : public View {
public:
    explicit NonogramView(Host& host) : View(host) {}

    int cur = 0;         // the puzzle open (or focused in the list)
    bool listing = true; // the list of puzzles, else playing `cur`
    nono::Board b;
    double elapsed = 0;
    std::vector<double> best;      // per puzzle: 0 unsolved, else the best time
    std::vector<std::string> kept; // per puzzle: its board and time in progress ("" none)

    const nono::Def& def() const { return nono::defs()[size_t(cur)]; }

    bool solved_ever(int i) const { return best[size_t(i)] > 0; }

    int solved_count() const {
        int n = 0;
        for (double v : best) {
            n += v > 0;
        }
        return n;
    }

    bool in_progress() const override { return !listing && !won_ && started_; }

    double seconds() const override { return elapsed; }

    void enter() override {
        if (best.empty()) {
            best.assign(size_t(nono::count()), 0), kept.assign(size_t(nono::count()), "");
        }
        if (!listing && b.cell.empty()) {
            open(cur);
        }
        h.redraw();
    }

    void leave() override {
        finish_stroke();
        menu_.open = false;
    }

    void load(const kit::Store& s) override {
        best.assign(size_t(nono::count()), 0);
        kept.assign(size_t(nono::count()), "");
        for (int i = 0; i < nono::count(); i++) {
            best[size_t(i)] = s.number("nono.best" + std::to_string(i), 0);
            kept[size_t(i)] = s.get("nono.p" + std::to_string(i));
        }
        cur = int(std::clamp(s.integer("nono.cur", 0), 0L, long(nono::count() - 1)));
        listing = s.integer("nono.list", 1) != 0;
        focus_ = cur;
        undo_ = s.list("nono.undo");
        tool_cross_ = s.integer("nono.cross", 0) != 0;
        if (!listing) {
            open(cur, false);
            undo_ = s.list("nono.undo");
            // A picture just solved comes back solved, its result showing.
            if (s.integer("nono.won", 0) && b.from(def(), s.get("nono.wonboard")) && b.solved(def())) {
                won_ = true;
                check_lines(false);
                restore_result_ = true;
            }
        }
    }

    void save(kit::Store& s) const override {
        for (int i = 0; i < nono::count(); i++) {
            if (best[size_t(i)] > 0) {
                s.set("nono.best" + std::to_string(i), best[size_t(i)]);
            }
            std::string k = kept[size_t(i)];
            if (!listing && i == cur && !won_) {
                k = kept_text();
            }
            if (k.empty()) {
                s.erase("nono.p" + std::to_string(i));
            } else {
                s.set("nono.p" + std::to_string(i), k);
            }
        }
        s.set("nono.cur", cur);
        s.set("nono.list", listing);
        s.set("nono.won", won_ && !listing);
        s.set("nono.wonboard", won_ && !listing ? b.text() : std::string());
        s.set("nono.cross", tool_cross_);
        std::vector<std::string> u(undo_.end() - long(std::min<size_t>(undo_.size(), 40)), undo_.end());
        s.set_list("nono.undo", u);
    }

    void update(const kit::Input& in, double dt) override {
        const double played = play_clock_.step(h.now());
        if (restore_result_) {
            restore_result_ = false;
            show_result(false);
        }
        animate(dt);
        if (listing) {
            return update_list(in);
        }
        if (result_.shown) {
            if (appear_ < 1) {
                appear_ = h.animations() ? std::min(1.0, appear_ + dt * 3) : 1;
                h.animate();
                h.redraw(Screen::Bottom);
            }
            const int r = result_.update(h, in);
            if (r == 1) {
                next_puzzle();
            }
            if (r == 2) {
                show_list();
            }
            return;
        }
        if (menu_.open) {
            const std::string id = menu_.update(h, in);
            if (id == "choice") {
                h.set_sounds(menu_.item("sounds")->choice == 0);
                h.save_soon();
            } else if (id == "list") {
                show_list();
            } else if (id == "restart") {
                restart();
            } else if (id == "games") {
                h.go_hub();
            }
            return;
        }
        tick(played);
        if (in.pressed(Button::Start) || in.pressed(Button::Select)) {
            finish_stroke();
            if (won_) {
                return; // the stroke in hand solved it
            }
            return in.pressed(Button::Start) ? open_menu() : show_list();
        }
        buttons(in);
        touch(in);
        top_touch(in);
    }

    void open_menu() {
        menu_.show({{"continue", h.tr("Continue")},
                    {"list", h.tr("All pictures")},
                    {"restart", h.tr("Start over")},
                    {"sounds", h.tr("Sounds"), {h.tr("On"), h.tr("Off")}, h.sounds_on() ? 0 : 1},
                    {"games", h.tr("All games")}},
                   h.tr("Picture logic"));
        h.haptic(kit::App::Haptic::Open);
        h.redraw();
    }

    void draw_top(Canvas& c) override;
    void draw_bottom(Canvas& c) override;

    bool command(const std::vector<std::string>& w) override {
        if (w.empty()) {
            return false;
        }
        if (w[0] == "open" && w.size() > 1) {
            return open(std::clamp(std::atoi(w[1].c_str()), 0, nono::count() - 1)), true;
        }
        if (w[0] == "list") {
            return show_list(), true;
        }
        if (w[0] == "menu") {
            return open_menu(), true;
        }
        if (w[0] == "fill" && w.size() > 2) { // fill X Y: the tool's action on one cell, as a tap
            touch_cell(std::atoi(w[1].c_str()), std::atoi(w[2].c_str()), false);
            end_stroke();
            return true;
        }
        if (w[0] == "solve" && w.size() > 1) { // solve N: the first N rows filled right (tests, screenshots)
            const int n = std::atoi(w[1].c_str());
            snapshot();
            for (int y = 0; y < std::min(n, def().h); y++) {
                for (int x = 0; x < def().w; x++) {
                    b.set(x, y, nono::on(def(), x, y) ? 1 : 2);
                }
            }
            started_ = true;
            check_lines(true);
            return true;
        }
        if (w[0] == "cross") {
            return tool_cross_ = !tool_cross_, h.redraw(), true;
        }
        if (w[0] == "undo") {
            return undo(), true;
        }
        return false;
    }

    std::string dump() const override {
        std::string s = "nonogram cur=" + std::to_string(cur) + " list=" + (listing ? "1" : "0") +
                        " board=" + b.text() + " solved=" + std::to_string(solved_count()) +
                        " won=" + (won_ ? "1" : "0") + " time=" + std::to_string(int(elapsed)) +
                        " cross=" + (tool_cross_ ? "1" : "0");
        if (!b.cell.empty()) {
            const Layout L = layout();
            s += " layout=" + std::to_string(L.gx) + "," + std::to_string(L.gy) + "," + std::to_string(L.cell) + "," +
                 std::to_string(L.cols) + "," + std::to_string(L.rows) + "," + std::to_string(wx_) + "," +
                 std::to_string(wy_);
        }
        return s;
    }

private:
    Menu menu_;
    Result result_;
    double appear_ = 1;
    bool won_ = false, started_ = false, tool_cross_ = false, show_focus_ = false, restore_result_ = false;
    std::vector<std::string> undo_;
    int cx_ = 0, cy_ = 0; // the pad's cursor
    int wx_ = 0, wy_ = 0; // the window's first column and row
    // A stroke: the cells along one line from where it began, all given the same action.
    bool stroking_ = false, pad_stroke_ = false;
    int sx_ = 0, sy_ = 0, ex_ = 0, ey_ = 0, axis_ = -1; // axis 0 along a row, 1 down a column
    uint8_t from_ = 0, to_ = 0;
    std::vector<uint8_t> before_;
    // Panning by the clues.
    bool panning_ = false;
    int pan_wx_ = 0, pan_wy_ = 0;
    std::vector<char> row_ok_, col_ok_;
    std::vector<double> row_glow_, col_glow_;
    std::vector<char> row_risen_, col_risen_; // landed in the picture above
    double reveal_ = 1;                       // the colour wipe once solved, 0..1
    // The list.
    int focus_ = 0;
    kit::Scroller list_;
    int press_tool_ = -1;

    // ---- layout ----------------------------------------------------------------------------------------------
    struct Layout {
        int cw, ch, cell, cols, rows, gx, gy, size;
    };

    Layout layout() const {
        const auto& d = def();
        int maxr = 1, maxc = 1;
        for (int y = 0; y < d.h; y++) {
            maxr = std::max(maxr, int(nono::row_clue(d, y).size()));
        }
        for (int x = 0; x < d.w; x++) {
            maxc = std::max(maxc, int(nono::col_clue(d, x).size()));
        }
        Layout L;
        L.cw = std::clamp(maxr * 22 + 16, 64, 170);
        L.ch = std::clamp(maxc * 22 + 12, 56, 150);
        const int gx0 = 12 + L.cw, gy0 = 8 + L.ch, gw = 628 - gx0, gh = 414 - gy0;
        L.cell = std::min({52, gw / d.w, gh / d.h});
        if (L.cell < 36) {
            L.cell = 44;
        }
        L.cols = std::min(d.w, gw / L.cell);
        L.rows = std::min(d.h, gh / L.cell);
        L.gx = gx0 + (gw - L.cols * L.cell) / 2;
        L.gy = gy0 + (gh - L.rows * L.cell) / 2;
        L.size = L.cell >= 40 ? 20 : 16;
        return L;
    }

    // The picture on the top panel.
    struct Pic {
        int x, y, cell;
    };

    Pic pic() const {
        const auto& d = def();
        const int cell = std::min(392 / d.w, 392 / d.h);
        return {24 + (400 - cell * d.w) / 2, 44 + (400 - cell * d.h) / 2, cell};
    }

    static Box tool_box(int t) {
        switch (t) {
        case 0:
            return {12, 424, 150, 50};
        case 1:
            return {168, 424, 126, 50};
        case 2:
            return {496, 424, 62, 50};
        default:
            return {562, 424, 62, 50};
        }
    }

    static Box tile(int i, double scroll) {
        return {16 + i % 5 * 122, 12 + i / 5 * 122 - int(std::lround(scroll)), 112, 112};
    }

    void clamp_window() {
        const Layout L = layout();
        wx_ = std::clamp(wx_, 0, def().w - L.cols);
        wy_ = std::clamp(wy_, 0, def().h - L.rows);
    }

    void follow_cursor() {
        const Layout L = layout();
        if (cx_ < wx_ + 1) {
            wx_ = cx_ - 1;
        }
        if (cx_ > wx_ + L.cols - 2) {
            wx_ = cx_ - L.cols + 2;
        }
        if (cy_ < wy_ + 1) {
            wy_ = cy_ - 1;
        }
        if (cy_ > wy_ + L.rows - 2) {
            wy_ = cy_ - L.rows + 2;
        }
        clamp_window();
    }

    // ---- puzzles ---------------------------------------------------------------------------------------------
    void open(int i, bool fresh_feel = true) {
        if (!listing && !b.cell.empty() && !won_) {
            park();
        }
        cur = i;
        focus_ = i;
        listing = false;
        won_ = false;
        result_ = Result{};
        undo_.clear();
        b.reset(def());
        elapsed = 0;
        cx_ = cy_ = wx_ = wy_ = 0;
        const auto f = split(kept[size_t(i)], ';');
        if (f.size() >= 2 && b.from(def(), f[0])) {
            elapsed = std::atof(f[1].c_str());
            if (f.size() > 2) {
                const auto p = split(f[2], ',');
                if (p.size() == 2) {
                    cx_ = std::atoi(p[0].c_str()), cy_ = std::atoi(p[1].c_str());
                }
            }
        } else {
            b.reset(def());
        }
        cx_ = std::clamp(cx_, 0, def().w - 1);
        cy_ = std::clamp(cy_, 0, def().h - 1);
        bool window = false;
        if (f.size() > 3) {
            const auto p = split(f[3], ',');
            if (p.size() == 2) {
                wx_ = std::atoi(p[0].c_str()), wy_ = std::atoi(p[1].c_str()), window = true;
            }
        }
        started_ = std::any_of(b.cell.begin(), b.cell.end(), [](uint8_t v) { return v != 0; });
        row_ok_.assign(size_t(def().h), 0);
        col_ok_.assign(size_t(def().w), 0);
        row_glow_.assign(size_t(def().h), 0);
        col_glow_.assign(size_t(def().w), 0);
        check_lines(false);
        row_risen_.assign(row_ok_.begin(), row_ok_.end());
        col_risen_.assign(col_ok_.begin(), col_ok_.end());
        reveal_ = 1;
        if (window) {
            clamp_window();
        } else {
            follow_cursor();
        }
        if (!fresh_feel) {
            return; // restoring in load(): no kit calls
        }
        h.haptic(kit::App::Haptic::Open);
        h.sfx(Sfx::Deal, .5);
        h.save_soon();
        h.redraw();
    }

    // Keep the open puzzle's board for later.
    void park() { kept[size_t(cur)] = started_ ? kept_text() : ""; }

    // A puzzle in progress: its board, time, cursor and window.
    std::string kept_text() const {
        return b.text() + ";" + std::to_string(elapsed) + ";" + std::to_string(cx_) + "," + std::to_string(cy_) + ";" +
               std::to_string(wx_) + "," + std::to_string(wy_);
    }

    void show_list() {
        if (!listing && !won_) {
            park();
        }
        listing = true;
        focus_ = cur;
        list_.max = std::max(0, ((nono::count() + 4) / 5) * 122 + 12 - 470);
        list_.to(std::clamp(focus_ / 5 * 122 - 120, 0, list_.max), h.now(), false);
        h.haptic(kit::App::Haptic::Back);
        h.save_soon();
        h.redraw();
    }

    void restart() {
        snapshot();
        undo_.back() += ";" + std::to_string(elapsed); // Undo brings the time back with the board
        b.reset(def());
        elapsed = 0;
        started_ = false;
        check_lines(false);
        row_risen_.assign(row_ok_.begin(), row_ok_.end());
        col_risen_.assign(col_ok_.begin(), col_ok_.end());
        h.haptic(kit::App::Haptic::Back);
        h.save_soon();
        h.redraw();
    }

    void next_puzzle() {
        int n = cur;
        for (int k = 1; k <= nono::count(); k++) {
            n = (cur + k) % nono::count();
            if (!solved_ever(n)) {
                break;
            }
        }
        kept[size_t(cur)].clear();
        won_ = false;
        open(n);
    }

    void tick(double played) {
        if (!started_ || won_) {
            return;
        }
        const int before = int(elapsed);
        elapsed += played;
        if (int(elapsed) != before) {
            h.redraw(Screen::Top);
        }
        h.wake_in(1000 - int(std::fmod(elapsed, 1.0) * 1000) + 5);
    }

    void animate(double dt) {
        bool top = false;
        for (auto* g : {&row_glow_, &col_glow_}) {
            for (auto& v : *g) {
                if (v > 0) {
                    v = std::max(0.0, v - dt / .8), top = true;
                }
            }
        }
        if (reveal_ < 1) {
            reveal_ = h.animations() ? std::min(1.0, reveal_ + dt / 1.4) : 1;
            top = true;
        }
        if (top) {
            h.animate();
            h.redraw(Screen::Top);
        }
        if (list_.step(h.now())) {
            h.animate();
            h.redraw(Screen::Bottom);
        }
    }

    void snapshot() {
        undo_.push_back(b.text());
        if (undo_.size() > 200) {
            undo_.erase(undo_.begin());
        }
    }

    void undo() {
        if (undo_.empty() || won_) {
            h.haptic(kit::App::Haptic::Edge);
            return;
        }
        const auto f = split(undo_.back(), ';');
        undo_.pop_back();
        b.from(def(), f[0]);
        if (f.size() > 1) {
            elapsed += std::atof(f[1].c_str());
        }
        started_ = started_ || std::any_of(b.cell.begin(), b.cell.end(), [](uint8_t v) { return v != 0; });
        check_lines(false);
        h.haptic(kit::App::Haptic::Back);
        h.sfx(Sfx::Pencil, .4);
        h.save_soon();
        h.redraw();
    }

    // Lines that just came right rise into the picture above; with `cross_rest` their unknown cells are crossed.
    void check_lines(bool fly_new) {
        const auto& d = def();
        std::vector<int> new_rows, new_cols;
        for (int y = 0; y < d.h; y++) {
            const bool ok = b.row_done(d, y);
            if (ok && !row_ok_[size_t(y)]) {
                new_rows.push_back(y);
            }
            row_ok_[size_t(y)] = ok;
            if (!ok && size_t(y) < row_risen_.size()) {
                row_risen_[size_t(y)] = 0;
            }
        }
        for (int x = 0; x < d.w; x++) {
            const bool ok = b.col_done(d, x);
            if (ok && !col_ok_[size_t(x)]) {
                new_cols.push_back(x);
            }
            col_ok_[size_t(x)] = ok;
            if (!ok && size_t(x) < col_risen_.size()) {
                col_risen_[size_t(x)] = 0;
            }
        }
        if (!fly_new) {
            return;
        }
        for (int y : new_rows) {
            for (int x = 0; x < d.w; x++) {
                if (!b.at(x, y)) {
                    b.set(x, y, 2);
                }
            }
            rise(0, y);
        }
        for (int x : new_cols) {
            for (int y = 0; y < d.h; y++) {
                if (!b.at(x, y)) {
                    b.set(x, y, 2);
                }
            }
            rise(1, x);
        }
        if (!new_rows.empty() || !new_cols.empty()) {
            h.sfx(Sfx::Line, .5, 0);
            h.haptic(kit::App::Haptic::Favourite);
        }
        if (b.solved(d)) {
            win();
        }
    }

    // A solved line's cells fly up from the grid below into the picture.
    void rise(int axis, int index) {
        const auto& d = def();
        const Layout L = layout();
        const Pic P = pic();
        auto land = [this, axis, index] {
            auto& risen = axis == 0 ? row_risen_ : col_risen_;
            auto& glow = axis == 0 ? row_glow_ : col_glow_;
            if (size_t(index) < risen.size()) {
                risen[size_t(index)] = 1, glow[size_t(index)] = 1;
            }
            h.redraw(Screen::Top);
        };
        const bool visible = axis == 0 ? index >= wy_ && index < wy_ + L.rows : index >= wx_ && index < wx_ + L.cols;
        if (!h.animations() || !visible) {
            return land();
        }
        kit::Flight f;
        f.from_screen = Screen::Bottom;
        f.to_screen = Screen::Top;
        std::vector<uint8_t> line = axis == 0 ? b.row(index) : b.col(index);
        if (axis == 0) {
            f.from = {L.gx - wx_ * L.cell, L.gy + (index - wy_) * L.cell, d.w * L.cell, L.cell};
            f.to = {P.x, P.y + index * P.cell, d.w * P.cell, P.cell};
        } else {
            f.from = {L.gx + (index - wx_) * L.cell, L.gy - wy_ * L.cell, L.cell, d.h * L.cell};
            f.to = {P.x + index * P.cell, P.y, P.cell, d.h * P.cell};
        }
        f.seconds = .5;
        f.arc = axis == 0 ? 20 : -20;
        const Rgb ink = h.look().accent;
        f.draw = [line, axis, ink](Canvas& c, const Box& at, double) {
            const int n = int(line.size());
            for (int k = 0; k < n; k++) {
                if (line[size_t(k)] != 1) {
                    continue;
                }
                if (axis == 0) {
                    const int x0 = at.x + k * at.w / n, x1 = at.x + (k + 1) * at.w / n;
                    c.rounded_rect(x0 + 1, at.y + 1, std::max(1, x1 - x0 - 2), std::max(1, at.h - 2), 3, ink);
                } else {
                    const int y0 = at.y + k * at.h / n, y1 = at.y + (k + 1) * at.h / n;
                    c.rounded_rect(at.x + 1, y0 + 1, std::max(1, at.w - 2), std::max(1, y1 - y0 - 2), 3, ink);
                }
            }
        };
        f.landed = land;
        h.fly(f);
    }

    void win() {
        won_ = true;
        const double prev = best[size_t(cur)];
        if (prev <= 0 || elapsed < prev) {
            best[size_t(cur)] = std::max(1.0, elapsed);
        }
        kept[size_t(cur)].clear();
        h.stats("nono").record(true, 0);
        reveal_ = h.animations() ? 0 : 1;
        h.sfx(Sfx::Win);
        h.haptic(kit::App::Haptic::Notify);
        show_result(true);
    }

    void show_result(bool animate) {
        result_.shown = true;
        result_.won = true;
        result_.focus = 0;
        result_.title = h.tr(def().name);
        result_.labels[0] = "Next picture";
        result_.labels[1] = "All pictures";
        result_.lines = {{h.tr("Time"), clock_text(elapsed)},
                         {h.tr("Best time"), clock_text(best[size_t(cur)])},
                         {h.tr("Pictures"), std::to_string(solved_count()) + " / " + std::to_string(nono::count())}};
        appear_ = animate && h.animations() ? 0 : 1;
        h.save_soon();
        h.redraw();
    }

    // ---- strokes ---------------------------------------------------------------------------------------------
    // What a stroke starting on this cell does: fill or erase with the fill tool, cross or clear with the cross.
    void begin_stroke(int x, int y, bool cross) {
        before_ = b.cell;
        stroking_ = true;
        sx_ = ex_ = x;
        sy_ = ey_ = y;
        axis_ = -1;
        from_ = b.at(x, y);
        if (cross) {
            to_ = from_ == 2 ? 0 : 2;
        } else {
            to_ = from_ == 1 ? 0 : 1;
        }
        apply_stroke();
    }

    void extend_stroke(int x, int y) {
        if (!stroking_) {
            return;
        }
        if (axis_ < 0 && (x != sx_ || y != sy_)) {
            axis_ = std::abs(x - sx_) >= std::abs(y - sy_) ? 0 : 1;
        }
        if (axis_ == 0) {
            ex_ = x, ey_ = sy_;
        } else if (axis_ == 1) {
            ex_ = sx_, ey_ = y;
        }
        apply_stroke();
    }

    void apply_stroke() {
        const auto& d = def();
        const int before_sum =
            std::count(b.cell.begin(), b.cell.end(), 1) * 3 + std::count(b.cell.begin(), b.cell.end(), 2);
        b.cell = before_;
        const int x0 = std::min(sx_, ex_), x1 = std::max(sx_, ex_), y0 = std::min(sy_, ey_), y1 = std::max(sy_, ey_);
        for (int y = std::max(0, y0); y <= std::min(d.h - 1, y1); y++) {
            for (int x = std::max(0, x0); x <= std::min(d.w - 1, x1); x++) {
                if (b.at(x, y) == from_) {
                    b.set(x, y, to_);
                }
            }
        }
        const int after_sum =
            std::count(b.cell.begin(), b.cell.end(), 1) * 3 + std::count(b.cell.begin(), b.cell.end(), 2);
        if (after_sum != before_sum) {
            h.haptic(kit::App::Haptic::Tick);
            h.sfx(to_ == 1 ? Sfx::Tap : Sfx::Pencil, .35);
        }
        h.redraw();
    }

    void end_stroke() {
        if (!stroking_) {
            return;
        }
        stroking_ = false;
        if (b.cell != before_) {
            undo_.push_back(std::string());
            for (uint8_t v : before_) {
                undo_.back() += char('0' + v);
            }
            started_ = true;
            check_lines(true);
            h.save_soon();
        }
        h.redraw();
    }

    // A stroke still in hand (a button or the finger down) counts as it is.
    void finish_stroke() {
        pad_stroke_ = false;
        end_stroke();
    }

    void touch_cell(int x, int y, bool keep) {
        begin_stroke(x, y, tool_cross_);
        if (!keep) {
            end_stroke();
        }
    }

    // ---- input -----------------------------------------------------------------------------------------------
    void buttons(const kit::Input& in) {
        if (!in.buttons_used) {
            return;
        }
        const auto& d = def();
        show_focus_ = true;
        const Layout L = layout();
        const bool away = !pad_stroke_ && (cx_ < wx_ || cx_ >= wx_ + L.cols || cy_ < wy_ || cy_ >= wy_ + L.rows);
        if (away && any_pressed(in, {Button::Up, Button::Down, Button::Left, Button::Right, Button::L, Button::R,
                                     Button::A, Button::B})) {
            // Moved out of sight by a finger: the first press only brings the cursor back.
            follow_cursor();
            h.haptic(kit::App::Haptic::Tick);
            h.redraw();
            return;
        }
        int x = cx_, y = cy_;
        if (in.pressed(Button::Left)) {
            x--;
        }
        if (in.pressed(Button::Right)) {
            x++;
        }
        if (in.pressed(Button::Up)) {
            y--;
        }
        if (in.pressed(Button::Down)) {
            y++;
        }
        if (in.pressed(Button::L)) {
            x -= 5;
        }
        if (in.pressed(Button::R)) {
            x += 5;
        }
        x = std::clamp(x, 0, d.w - 1);
        y = std::clamp(y, 0, d.h - 1);
        if (x != cx_ || y != cy_) {
            cx_ = x, cy_ = y;
            follow_cursor();
            if (pad_stroke_) {
                extend_stroke(cx_, cy_);
            } else {
                h.haptic(kit::App::Haptic::Tick);
            }
            h.redraw();
        } else if (in.pressed(Button::Left) || in.pressed(Button::Right) || in.pressed(Button::Up) ||
                   in.pressed(Button::Down)) {
            h.haptic(kit::App::Haptic::Edge);
        }
        if (in.pressed(Button::A) || in.pressed(Button::B)) {
            pad_stroke_ = true;
            begin_stroke(cx_, cy_, tool_cross_ || in.pressed(Button::B)); // A the tool lit below, B always crosses
        }
        if (pad_stroke_ && !in.held(Button::A) && !in.held(Button::B)) {
            pad_stroke_ = false;
            end_stroke();
        }
        if (in.pressed(Button::X)) {
            tool_cross_ = !tool_cross_;
            h.haptic(kit::App::Haptic::Select);
            h.redraw();
        }
        if (in.pressed(Button::Y)) {
            undo();
        }
    }

    bool cell_at(int px, int py, int& x, int& y) const {
        const Layout L = layout();
        if (px < L.gx || py < L.gy || px >= L.gx + L.cols * L.cell || py >= L.gy + L.rows * L.cell) {
            return false;
        }
        x = wx_ + (px - L.gx) / L.cell;
        y = wy_ + (py - L.gy) / L.cell;
        return true;
    }

    void touch(const kit::Input& in) {
        const auto& t = in.touch;
        const Layout L = layout();
        if (t.began) {
            show_focus_ = false;
            press_tool_ = -1;
            int x, y;
            if (cell_at(t.start_x, t.start_y, x, y)) {
                cx_ = x, cy_ = y;
                begin_stroke(x, y, tool_cross_);
            } else if (t.start_y < 418) {
                panning_ = true;
                pan_wx_ = wx_, pan_wy_ = wy_;
            }
            for (int k = 0; k < 4; k++) {
                if (tool_box(k).contains(t.start_x, t.start_y)) {
                    press_tool_ = k;
                }
            }
        }
        if (t.down && stroking_ && !pad_stroke_) {
            // A finger past the edge stops at the last cell in sight.
            const int x = wx_ + std::clamp((t.x - L.gx) / std::max(1, L.cell), 0, L.cols - 1);
            const int y = wy_ + std::clamp((t.y - L.gy) / std::max(1, L.cell), 0, L.rows - 1);
            if (x != ex_ || y != ey_) {
                extend_stroke(x, y);
            }
        }
        if (t.down && panning_ && t.moved) {
            // Dragging the row clues moves up and down, the column clues across, the corner both ways.
            const bool across = t.start_y < L.gy, down = t.start_x < L.gx;
            if (across || !down) {
                wx_ = pan_wx_ - (t.x - t.start_x) / L.cell;
            }
            if (down || !across) {
                wy_ = pan_wy_ - (t.y - t.start_y) / L.cell;
            }
            clamp_window();
            h.redraw();
        }
        if (!t.ended) {
            return;
        }
        if (stroking_ && !pad_stroke_) {
            end_stroke();
        }
        panning_ = false;
        if (!t.tap()) {
            return;
        }
        if (tool_box(0).contains(t.x, t.y) || tool_box(1).contains(t.x, t.y)) {
            tool_cross_ = tool_box(1).contains(t.x, t.y);
            h.haptic(kit::App::Haptic::Select);
            h.redraw();
        }
        if (tool_box(2).contains(t.x, t.y)) {
            undo();
        }
        if (tool_box(3).contains(t.x, t.y)) {
            open_menu();
        }
    }

    // A tap on the picture above (the RG DS) brings that part of the grid below.
    void top_touch(const kit::Input& in) {
        const auto& t = in.top_touch;
        if (!(t.began || (t.down && t.moved))) {
            return;
        }
        const Pic P = pic();
        const Layout L = layout();
        const int x = (t.x - P.x) / std::max(1, P.cell), y = (t.y - P.y) / std::max(1, P.cell);
        if (x < 0 || y < 0 || x >= def().w || y >= def().h) {
            return;
        }
        wx_ = x - L.cols / 2;
        wy_ = y - L.rows / 2;
        clamp_window();
        cx_ = x, cy_ = y;
        h.redraw();
    }

    void update_list(const kit::Input& in) {
        const int n = nono::count();
        list_.max = std::max(0, ((n + 4) / 5) * 122 + 12 - 470);
        if (list_.touch(in, h.now())) {
            h.redraw(Screen::Bottom);
        }
        if (in.buttons_used) {
            int f = focus_;
            if (in.pressed(Button::Left)) {
                f--;
            }
            if (in.pressed(Button::Right)) {
                f++;
            }
            if (in.pressed(Button::Up)) {
                f -= 5;
            }
            if (in.pressed(Button::Down)) {
                f += 5;
            }
            f = std::clamp(f, 0, n - 1);
            if (f != focus_) {
                focus_ = f;
                h.haptic(kit::App::Haptic::Tick);
                const int y = focus_ / 5 * 122;
                if (y < list_.scroll) {
                    list_.to(y, h.now(), h.animations());
                }
                if (y + 122 > list_.scroll + 470) {
                    list_.to(y + 122 - 470 + 12, h.now(), h.animations());
                }
                h.redraw();
            }
            if (in.pressed(Button::A)) {
                open(focus_);
            }
            if (in.pressed(Button::B)) {
                h.go_hub();
            }
        }
        if (in.touch.tap() && !list_.dragging()) {
            for (int i = 0; i < n; i++) {
                if (tile(i, list_.offset()).contains(in.touch.x, in.touch.y)) {
                    focus_ = i;
                    return open(i);
                }
            }
        }
        if (in.touch.began || in.touch.ended) {
            h.redraw(Screen::Bottom);
        }
    }

    void draw_picture(Canvas& c, int x0, int y0, int cell, int index, bool colour, bool board, double wipe = 1) const;
    void draw_list_top(Canvas& c);
    void draw_list_bottom(Canvas& c);
};

// The picture of puzzle `index` at a cell size: in colour (wiped in left to right by `wipe`), or the board's
// filled cells in ink when `board`, else a quiet blank.
inline void NonogramView::draw_picture(Canvas& c, int x0, int y0, int cell, int index, bool colour, bool board,
                                       double wipe) const {
    const auto& l = h.look();
    const auto& d = nono::defs()[size_t(index)];
    const Rgb blank = l.dark ? play::mix(l.background, l.panel, 160) : hex(0xCDD5DF);
    c.fill_rect(x0, y0, d.w * cell, d.h * cell, blank);
    const int gap = cell >= 10 ? 1 : 0;
    for (int y = 0; y < d.h; y++) {
        for (int x = 0; x < d.w; x++) {
            const double at = (x + y) / double(d.w + d.h);
            if (colour && wipe >= at) {
                if (nono::on(d, x, y)) {
                    c.fill_rect(x0 + x * cell, y0 + y * cell, cell, cell, nono::colour(d, x, y));
                }
                continue;
            }
            if (!board || index != cur) {
                continue;
            }
            const uint8_t v = b.at(x, y);
            if (v == 1) {
                const bool firm = row_risen_.size() > size_t(y) && (row_risen_[size_t(y)] || col_risen_[size_t(x)]);
                const double glow = std::max(row_glow_[size_t(y)], col_glow_[size_t(x)]);
                Rgb ink = firm ? (l.dark ? l.ink : hex(0x23262E)) : play::mix(l.ink, blank, 120);
                if (glow > 0) {
                    ink = play::mix(ink, l.accent, int(255 * glow));
                }
                c.fill_rect(x0 + x * cell + gap, y0 + y * cell + gap, cell - 2 * gap, cell - 2 * gap, ink);
            } else if (v == 2 && cell >= 12) {
                c.fill_rect(x0 + x * cell + cell / 2 - 1, y0 + y * cell + cell / 2 - 1, 2, 2, l.line);
            }
        }
    }
}

inline void NonogramView::draw_list_top(Canvas& c) {
    const auto& l = h.look();
    c.fill(l.background);
    header(c, h, h.tr("Picture logic"),
           h.trf("{0} of {1} solved", {std::to_string(solved_count()), std::to_string(nono::count())}));
    const auto& d = nono::defs()[size_t(focus_)];
    const int cell = std::min(320 / d.w, 320 / d.h);
    const int px = 40 + (320 - cell * d.w) / 2, py = 72 + (320 - cell * d.h) / 2;
    play::soft_round(c, 28, 66, 344, 344, 16, l.shadow(), l.dark ? 90 : 30);
    c.rounded_rect(28, 60, 344, 344, 16, l.panel);
    const bool solved = solved_ever(focus_);
    if (solved) {
        draw_picture(c, px, py, cell, focus_, true, false);
    } else {
        // Unsolved: the board so far when it is in progress, else just its grid.
        const Rgb blank = l.dark ? play::mix(l.background, l.panel, 160) : hex(0xCDD5DF);
        c.fill_rect(px, py, d.w * cell, d.h * cell, blank);
        const auto f = split(kept[size_t(focus_)], ';');
        nono::Board k;
        if (focus_ == cur && !listing) {
            k = b;
        } else if (!f.empty()) {
            k.from(d, f[0]);
        }
        for (int y = 0; y < d.h; y++) {
            for (int x = 0; x < d.w; x++) {
                if (!k.cell.empty() && k.at(x, y) == 1) {
                    c.fill_rect(px + x * cell + 1, py + y * cell + 1, cell - 2, cell - 2, play::mix(l.ink, blank, 100));
                }
                c.fill_rect(px + x * cell, py + y * cell, cell, 1, l.panel, 120);
                c.fill_rect(px + x * cell, py + y * cell, 1, cell, l.panel, 120);
            }
        }
        if (k.cell.empty() || std::all_of(k.cell.begin(), k.cell.end(), [](uint8_t v) { return v == 0; })) {
            kit::text(c, h.font(), 200, h.font().centred(36, 232), "?", 36, l.muted, 0);
        }
    }
    const int rx = 400;
    kit::text(c, h.font(), rx, 104, solved ? h.tr(d.name) : h.trf("Picture {0}", {std::to_string(focus_ + 1)}), 28,
              l.ink);
    kit::text(c, h.font(), rx, 140, std::to_string(d.w) + " × " + std::to_string(d.h), 20, l.muted);
    if (solved) {
        kit::text(c, h.font(), rx, 176, h.trf("Best {0}", {clock_text(best[size_t(focus_)])}), 20, l.accent);
    } else if (!kept[size_t(focus_)].empty()) {
        kit::text(c, h.font(), rx, 176, h.tr("In progress"), 20, l.accent);
    } else {
        kit::text(c, h.font(), rx, 176, h.tr("Not solved yet"), 20, l.muted);
    }
    kit::key_hints(c, l, h.font(), 320, 464, {{"A", h.tr("Play")}, {"B", h.tr("All games")}}, 0, 16);
}

inline void NonogramView::draw_list_bottom(Canvas& c) {
    const auto& l = h.look();
    play::backdrop(c, l);
    const double off = list_.offset();
    for (int i = 0; i < nono::count(); i++) {
        const Box t = tile(i, off);
        if (t.y > 480 || t.y + t.h < 0) {
            continue;
        }
        const auto& d = nono::defs()[size_t(i)];
        const bool f = i == focus_;
        if (f) {
            c.rounded_rect(t.x - 4, t.y - 4, t.w + 8, t.h + 8, 18, l.accent);
            c.rounded_rect(t.x - 2, t.y - 2, t.w + 4, t.h + 4, 16, l.background);
        }
        play::raised(c, l, t.x, t.y, t.w, t.h, 14, l.panel);
        const int cell = std::max(1, 72 / std::max(d.w, d.h));
        const int px = t.x + (t.w - cell * d.w) / 2, py = t.y + 10 + (76 - cell * d.h) / 2;
        if (solved_ever(i)) {
            draw_picture(c, px, py, cell, i, true, false);
        } else {
            c.rounded_rect(t.x + 18, t.y + 12, t.w - 36, 72, 8, l.dark ? l.background : hex(0xCDD5DF));
            kit::text(c, h.font(), t.x + t.w / 2, h.font().centred(28, t.y + 48), kept[size_t(i)].empty() ? "?" : "…",
                      28, kept[size_t(i)].empty() ? l.muted : l.accent, 0);
        }
        kit::text(c, h.font(), t.x + t.w / 2, t.y + t.h - 9, std::to_string(d.w) + "×" + std::to_string(d.h), 16,
                  solved_ever(i) ? l.accent : l.muted, 0);
        play::touch_target(t);
    }
}

inline void NonogramView::draw_top(Canvas& c) {
    if (listing) {
        return draw_list_top(c);
    }
    const auto& l = h.look();
    c.fill(l.background);
    const auto& d = def();
    const Pic P = pic();
    play::soft_round(c, P.x - 10, P.y - 4, d.w * P.cell + 20, d.h * P.cell + 20, 14, l.shadow(), l.dark ? 90 : 30);
    c.rounded_rect(P.x - 10, P.y - 10, d.w * P.cell + 20, d.h * P.cell + 20, 14, l.panel);
    draw_picture(c, P.x, P.y, P.cell, cur, won_, true, reveal_);
    // The part the lower panel shows.
    if (!won_) {
        const Layout L = layout();
        if (L.cols < d.w || L.rows < d.h) {
            const Box w{P.x + wx_ * P.cell - 2, P.y + wy_ * P.cell - 2, L.cols * P.cell + 4, L.rows * P.cell + 4};
            for (int k = 0; k < 3; k++) {
                c.fill_rect(w.x, w.y + k, w.w, 1, l.accent);
                c.fill_rect(w.x, w.y + w.h - 1 - k, w.w, 1, l.accent);
                c.fill_rect(w.x + k, w.y, 1, w.h, l.accent);
                c.fill_rect(w.x + w.w - 1 - k, w.y, 1, w.h, l.accent);
            }
        }
        if (show_focus_) {
            c.rounded_rect(P.x + cx_ * P.cell + P.cell / 2 - 3, P.y + cy_ * P.cell + P.cell / 2 - 3, 6, 6, 3, l.accent);
        }
    }
    const int rx = 452;
    int rows_done = 0, cols_done = 0;
    for (char v : row_ok_) {
        rows_done += v;
    }
    for (char v : col_ok_) {
        cols_done += v;
    }
    if (won_ && reveal_ > .5) {
        kit::text(c, h.font(), rx, 92, h.tr(d.name), 28, l.accent);
        kit::text(c, h.font(), rx, 128, h.tr("Solved"), 20, l.muted);
    } else {
        kit::text(c, h.font(), rx, 92, h.trf("Picture {0}", {std::to_string(cur + 1)}), 24, l.ink);
        kit::text(c, h.font(), rx, 124, std::to_string(d.w) + " × " + std::to_string(d.h), 20, l.muted);
    }
    kit::text(c, h.font(), rx, 186, clock_text(elapsed), 36, l.ink);
    kit::text(c, h.font(), rx, 222,
              h.trf("{0} of {1} lines", {std::to_string(rows_done + cols_done), std::to_string(d.w + d.h)}), 16,
              l.muted);
    const double frac = double(rows_done + cols_done) / (d.w + d.h);
    play::meter(c, l, {rx, 234, 160, 12}, frac, l.accent);
    std::vector<kit::Hint> hints;
    if (menu_.open || result_.shown) {
        hints = {{"A", h.tr("Choose")}, {"B", h.tr("Back")}};
    } else {
        hints = {{"A", tool_cross_ ? h.tr("Cross") : h.tr("Fill")},
                 {"B", h.tr("Cross")},
                 {"X", h.tr("Tool")},
                 {"Y", h.tr("Undo")},
                 {"SELECT", h.tr("Pictures")}};
    }
    kit::key_hints(c, l, h.font(), 320, 464, hints, 0, 16);
}

inline void NonogramView::draw_bottom(Canvas& c) {
    if (listing) {
        return draw_list_bottom(c);
    }
    const auto& l = h.look();
    play::backdrop(c, l);
    const auto& d = def();
    const Layout L = layout();
    const Rgb paper = l.dark ? l.panel : hex(0xFFFDF8);
    const Rgb ink = l.dark ? l.ink : hex(0x23262E);
    // Clue strips behind the clues.
    c.rounded_rect(L.gx - L.cw + 4, L.gy, L.cw - 8, L.rows * L.cell, 10, l.panel, 230);
    c.rounded_rect(L.gx, L.gy - L.ch + 4, L.cols * L.cell, L.ch - 8, 10, l.panel, 230);
    // The grid.
    c.fill_rect(L.gx - 2, L.gy - 2, L.cols * L.cell + 4, L.rows * L.cell + 4, l.line);
    for (int vy = 0; vy < L.rows; vy++) {
        for (int vx = 0; vx < L.cols; vx++) {
            const int x = wx_ + vx, y = wy_ + vy;
            const Box cb{L.gx + vx * L.cell, L.gy + vy * L.cell, L.cell, L.cell};
            const bool lit_line = show_focus_ && (x == cx_ || y == cy_);
            Rgb ground = lit_line ? play::mix(paper, l.accent, 36) : paper;
            c.fill_rect(cb.x + 1, cb.y + 1, cb.w - 2, cb.h - 2, ground);
            const uint8_t v = b.at(x, y);
            if (v == 1) {
                c.rounded_rect(cb.x + 3, cb.y + 3, cb.w - 6, cb.h - 6, 5, ink);
            } else if (v == 2) {
                const double m = cb.w * .3;
                kit::line(c, cb.x + m, cb.y + m, cb.x + cb.w - m, cb.y + cb.h - m, 2.4, l.muted);
                kit::line(c, cb.x + m, cb.y + cb.h - m, cb.x + cb.w - m, cb.y + m, 2.4, l.muted);
            }
        }
    }
    // Every fifth line stronger.
    for (int vx = 0; vx <= L.cols; vx++) {
        if ((wx_ + vx) % 5 == 0) {
            c.fill_rect(L.gx + vx * L.cell - 1, L.gy, 2, L.rows * L.cell, l.muted);
        }
    }
    for (int vy = 0; vy <= L.rows; vy++) {
        if ((wy_ + vy) % 5 == 0) {
            c.fill_rect(L.gx, L.gy + vy * L.cell - 1, L.cols * L.cell, 2, l.muted);
        }
    }
    if (show_focus_ && cx_ >= wx_ && cx_ < wx_ + L.cols && cy_ >= wy_ && cy_ < wy_ + L.rows) {
        const Box cb{L.gx + (cx_ - wx_) * L.cell, L.gy + (cy_ - wy_) * L.cell, L.cell, L.cell};
        for (int k = 0; k < 3; k++) {
            c.fill_rect(cb.x + k, cb.y + k, cb.w - 2 * k, 1, l.accent);
            c.fill_rect(cb.x + k, cb.y + cb.h - 1 - k, cb.w - 2 * k, 1, l.accent);
            c.fill_rect(cb.x + k, cb.y + k, 1, cb.h - 2 * k, l.accent);
            c.fill_rect(cb.x + cb.w - 1 - k, cb.y + k, 1, cb.h - 2 * k, l.accent);
        }
    }
    // Clues: muted once their line is right.
    for (int vy = 0; vy < L.rows; vy++) {
        const int y = wy_ + vy;
        const auto cl = nono::row_clue(d, y);
        const bool ok = row_ok_[size_t(y)];
        int x = L.gx - 10;
        const int base = h.font().centred(L.size, L.gy + vy * L.cell + L.cell / 2);
        if (show_focus_ && y == cy_) {
            c.rounded_rect(L.gx - L.cw + 6, L.gy + vy * L.cell + 2, L.cw - 12, L.cell - 4, 8, l.focus);
        }
        for (int k = int(cl.size()) - 1; k >= 0; k--) {
            const std::string s = std::to_string(cl[size_t(k)]);
            kit::text(c, h.font(), x, base, s, L.size, ok ? l.line : l.ink, 1);
            x -= std::max(18, h.font().measure(s, L.size) + 8);
        }
        if (cl.empty()) {
            kit::text(c, h.font(), x, base, "0", L.size, l.line, 1);
        }
    }
    for (int vx = 0; vx < L.cols; vx++) {
        const int x = wx_ + vx;
        const auto cl = nono::col_clue(d, x);
        const bool ok = col_ok_[size_t(x)];
        const int cxp = L.gx + vx * L.cell + L.cell / 2;
        if (show_focus_ && x == cx_) {
            c.rounded_rect(L.gx + vx * L.cell + 2, L.gy - L.ch + 6, L.cell - 4, L.ch - 12, 8, l.focus);
        }
        int y = L.gy - 10;
        for (int k = int(cl.size()) - 1; k >= 0; k--) {
            kit::text(c, h.font(), cxp, y, std::to_string(cl[size_t(k)]), L.size, ok ? l.line : l.ink, 0);
            y -= L.size + 4;
        }
        if (cl.empty()) {
            kit::text(c, h.font(), cxp, y, "0", L.size, l.line, 0);
        }
    }
    // The tools.
    const bool cross = tool_cross_;
    word_button(c, h, tool_box(0), "", !cross, false);
    draw_glyph(c, Glyph::Fill, tool_box(0).x + 24, tool_box(0).y + 25, 30, !cross ? l.on_accent : l.ink);
    label_text(c, h, tool_box(0).x + 42, tool_box(0).y + 25, tool_box(0).w - 48, h.tr("Fill"),
               !cross ? l.on_accent : l.ink);
    word_button(c, h, tool_box(1), "", cross, false);
    draw_glyph(c, Glyph::Cross, tool_box(1).x + 24, tool_box(1).y + 25, 30, cross ? l.on_accent : l.ink);
    label_text(c, h, tool_box(1).x + 42, tool_box(1).y + 25, tool_box(1).w - 48, h.tr("Cross"),
               cross ? l.on_accent : l.ink);
    tool_button(c, h, tool_box(2), Glyph::Undo, "", false, false, 0, !undo_.empty());
    tool_button(c, h, tool_box(3), Glyph::Menu, "", false);
    if (L.cols < d.w || L.rows < d.h) {
        note_text(c, h, 395, 449, 192, h.tr("Drag the clues to move"), 0);
    }
    menu_.draw(c, h);
    result_.draw(c, h, kit::ease_out(appear_));
}

} // namespace puzzles
