// SPDX-License-Identifier: GPL-3.0-or-later
// Notes: the notebook itself. A page is a 1600 x 1200 sheet (page units; landscape, as the top panel) holding
// handwriting strokes and typed text blocks; edits go through Ops so undo/redo is exact; each page lives in its own
// small text file (pages/<id>.txt) so the app's state.ini stays a few lines.
//
// The page file:
//   notes-page 1
//   paper lined|dotted|plain
//   s <p|m> <colour> x,y,w dx,dy,w dx,dy,w ...    a stroke: the first point absolute, then steps, in half page
//                                                 units; w in tenths
//   t <colour> <x> <baseline> <text, \n and \\ escaped>
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace notes {

constexpr int page_w = 1600, page_h = 1200;
constexpr int line_gap = 80, first_line = 160, last_line = 1120, margin_x = 120;
constexpr int text_size = 60;     // page units: 20 on the top panel, 120 in the writing window
constexpr double pen_width = 4.5; // page units at a calm pace
constexpr double marker_width = 22;
constexpr int colours = 4;

enum class Paper {
    Lined,
    Dotted,
    Plain
};

inline const char* paper_name(Paper p) {
    return p == Paper::Lined ? "lined" : p == Paper::Dotted ? "dotted" : "plain";
}

inline Paper paper_from(const std::string& s) {
    return s == "dotted" ? Paper::Dotted : s == "plain" ? Paper::Plain : Paper::Lined;
}

struct Point {
    float x = 0, y = 0, w = 0;
};

struct Item {
    char kind = 's'; // 's' a stroke, 't' a text block
    char tool = 'p'; // strokes: 'p' pen, 'm' marker
    int colour = 0;
    std::vector<Point> pts; // strokes
    float x = 0, y = 0;     // text: the first line's left end on its baseline
    std::string text;

    // Text lines sit on the ruling, one gap apart.
    std::vector<std::string> lines() const {
        std::vector<std::string> out;
        std::string cur;
        for (char c : text) {
            if (c == '\n') {
                out.push_back(cur), cur.clear();
            } else {
                cur += c;
            }
        }
        out.push_back(cur);
        return out;
    }

    // Bounds in page units (text widths need the font: `text_w` measures one line at text_size).
    template <class Measure> void bounds(float& x0, float& y0, float& x1, float& y1, Measure text_w) const {
        if (kind == 't') {
            const auto ls = lines();
            float w = 0;
            for (const auto& l : ls) {
                w = std::max(w, float(text_w(l)));
            }
            x0 = x, x1 = x + std::max(w, 20.f);
            y0 = y - text_size * .8f, y1 = y + text_size * .25f + float(ls.size() - 1) * line_gap;
            return;
        }
        x0 = y0 = 1e9f, x1 = y1 = -1e9f;
        for (const auto& p : pts) {
            x0 = std::min(x0, p.x - p.w), y0 = std::min(y0, p.y - p.w);
            x1 = std::max(x1, p.x + p.w), y1 = std::max(y1, p.y + p.w);
        }
    }
};

// One undoable change: items taken out (at their indices then) and items put in (at theirs).
struct Op {
    std::vector<std::pair<int, Item>> removed, added;
};

struct Page {
    std::string id;
    Paper paper = Paper::Lined;
    std::vector<Item> items;
    std::vector<Op> undo, redo; // in memory only
    int version = 0;            // bumped on every change (render caches key on it)
    double wx = -1, wy = -1;    // where the writing window was on this page (-1: not yet: the first line)
    mutable bool dirty = false; // not yet written to its file

    bool empty() const { return items.empty(); }

    int strokes() const {
        int n = 0;
        for (const auto& i : items) {
            n += i.kind == 's';
        }
        return n;
    }

    int texts() const { return int(items.size()) - strokes(); }

    void apply(const Op& op, bool forward) {
        const auto& out = forward ? op.removed : op.added;
        const auto& in = forward ? op.added : op.removed;
        for (auto it = out.rbegin(); it != out.rend(); ++it) {
            if (it->first >= 0 && it->first < int(items.size())) {
                items.erase(items.begin() + it->first);
            }
        }
        for (const auto& [at, item] : in) {
            items.insert(items.begin() + std::clamp(at, 0, int(items.size())), item);
        }
        version++;
        dirty = true;
    }

    void commit(Op op) {
        if (op.removed.empty() && op.added.empty()) {
            return;
        }
        std::sort(op.removed.begin(), op.removed.end(), [](auto& a, auto& b) { return a.first < b.first; });
        std::sort(op.added.begin(), op.added.end(), [](auto& a, auto& b) { return a.first < b.first; });
        apply(op, true);
        undo.push_back(std::move(op));
        if (undo.size() > 200) {
            undo.erase(undo.begin());
        }
        redo.clear();
    }

    bool step_back() {
        if (undo.empty()) {
            return false;
        }
        apply(undo.back(), false);
        redo.push_back(std::move(undo.back()));
        undo.pop_back();
        return true;
    }

    bool step_forward() {
        if (redo.empty()) {
            return false;
        }
        apply(redo.back(), true);
        undo.push_back(std::move(redo.back()));
        redo.pop_back();
        return true;
    }
};

// ---- the page file ----------------------------------------------------------------------------------------------

inline std::string escape_text(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '\\') {
            out += "\\\\";
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            continue;
        } else {
            out += c;
        }
    }
    return out;
}

inline std::string unescape_text(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            out += s[i + 1] == 'n' ? '\n' : s[i + 1], i++;
        } else {
            out += s[i];
        }
    }
    return out;
}

inline std::string serialise(const Page& p) {
    std::string out = "notes-page 1\npaper " + std::string(paper_name(p.paper)) + "\n";
    char buf[64];
    for (const auto& it : p.items) {
        if (it.kind == 't') {
            if (it.text.find_first_not_of(" \n") == std::string::npos) {
                continue;
            }
            std::snprintf(buf, sizeof buf, "t %d %d %d ", it.colour, int(std::lround(it.x)), int(std::lround(it.y)));
            out += buf + escape_text(it.text) + "\n";
            continue;
        }
        if (it.pts.empty()) {
            continue;
        }
        std::snprintf(buf, sizeof buf, "s %c %d", it.tool, it.colour);
        out += buf;
        int px = 0, py = 0;
        for (size_t i = 0; i < it.pts.size(); i++) {
            const int x = int(std::lround(it.pts[i].x * 2)), y = int(std::lround(it.pts[i].y * 2));
            const int w = int(std::lround(it.pts[i].w * 10));
            std::snprintf(buf, sizeof buf, " %d,%d,%d", i ? x - px : x, i ? y - py : y, w);
            out += buf;
            px = x, py = y;
        }
        out += "\n";
    }
    return out;
}

inline bool parse(const std::string& textfile, Page& p) {
    std::istringstream in(textfile);
    std::string line;
    if (!std::getline(in, line) || line.rfind("notes-page", 0) != 0) {
        return false;
    }
    p.items.clear();
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.rfind("paper ", 0) == 0) {
            p.paper = paper_from(line.substr(6));
        } else if (line.rfind("s ", 0) == 0) {
            std::istringstream ws(line.substr(2));
            Item it;
            std::string tool;
            ws >> tool >> it.colour;
            it.tool = tool == "m" ? 'm' : 'p';
            it.colour = std::clamp(it.colour, 0, colours - 1);
            int x = 0, y = 0;
            bool first = true;
            for (std::string tok; ws >> tok;) {
                int a = 0, b = 0, w = 0;
                if (std::sscanf(tok.c_str(), "%d,%d,%d", &a, &b, &w) != 3) {
                    continue;
                }
                x = first ? a : x + a, y = first ? b : y + b, first = false;
                it.pts.push_back({float(x) / 2, float(y) / 2, float(w) / 10});
            }
            if (!it.pts.empty()) {
                p.items.push_back(std::move(it));
            }
        } else if (line.rfind("t ", 0) == 0) {
            Item it;
            it.kind = 't';
            int x = 0, y = 0, n = 0;
            if (std::sscanf(line.c_str() + 2, "%d %d %d %n", &it.colour, &x, &y, &n) < 3) {
                continue;
            }
            it.colour = std::clamp(it.colour, 0, colours - 1);
            it.x = float(x), it.y = float(y);
            it.text = unescape_text(line.substr(2 + size_t(n)));
            p.items.push_back(std::move(it));
        }
    }
    return true;
}

inline bool write_atomic(const std::string& path, const std::string& body) {
    const std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) {
            return false;
        }
        f << body;
        f.flush();
        if (!f) {
            return false;
        }
    }
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    return !ec;
}

inline bool read_file(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        return false;
    }
    std::ostringstream s;
    s << f.rdbuf();
    out = s.str();
    return true;
}

// ---- geometry ----------------------------------------------------------------------------------------------------

inline double seg_distance(double px, double py, double x0, double y0, double x1, double y1) {
    const double dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
    const double t = len2 > 0 ? std::clamp(((px - x0) * dx + (py - y0) * dy) / len2, 0.0, 1.0) : 0;
    const double ex = x0 + dx * t - px, ey = y0 + dy * t - py;
    return std::sqrt(ex * ex + ey * ey);
}

// Does a circle at (x, y) of radius r touch the stroke?
inline bool stroke_hit(const Item& s, double x, double y, double r) {
    if (s.pts.size() == 1) {
        return std::hypot(s.pts[0].x - x, s.pts[0].y - y) <= r + s.pts[0].w;
    }
    for (size_t i = 1; i < s.pts.size(); i++) {
        const auto &a = s.pts[i - 1], &b = s.pts[i];
        if (seg_distance(x, y, a.x, a.y, b.x, b.y) <= r + std::max(a.w, b.w) / 2) {
            return true;
        }
    }
    return false;
}

// A finger's jitter taken out: each inner point pulled a quarter of the way to its neighbours' middle, twice.
inline void smooth(std::vector<Point>& p) {
    for (int pass = 0; pass < 2 && p.size() > 2; pass++) {
        std::vector<Point> q = p;
        for (size_t i = 1; i + 1 < p.size(); i++) {
            q[i].x = (p[i - 1].x + 2 * p[i].x + p[i + 1].x) / 4;
            q[i].y = (p[i - 1].y + 2 * p[i].y + p[i + 1].y) / 4;
        }
        p = std::move(q);
    }
}

// The nearest ruled baseline to y.
inline int snap_baseline(double y) {
    const int n = int(std::lround((y - first_line) / line_gap));
    return first_line + std::clamp(n, 0, (last_line - first_line) / line_gap) * line_gap;
}

} // namespace notes
