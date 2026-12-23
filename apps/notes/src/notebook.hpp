// SPDX-License-Identifier: GPL-3.0-or-later
// Notes: the notes themselves, their files, and how a note's text is laid out as a page.
//
// A note is plain text. Its first line is its title; a line that starts with "[ ] " or "[x] " is a checklist item.
// Each note is one small file, notes/<id>.txt:
//   rgds-note 1
//   created <unix seconds>
//   modified <unix seconds>
//   pinned 0|1
//   <an empty line, then the text as it is>
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace notes {

struct Note {
    std::string id;
    std::string text;
    long long created = 0, modified = 0;
    bool pinned = false;
    mutable bool dirty = false; // not yet written to its file
};

// ---- UTF-8 -------------------------------------------------------------------------------------------------------

inline size_t next_char(const std::string& s, size_t i) {
    if (i >= s.size()) {
        return s.size();
    }
    i++;
    while (i < s.size() && (static_cast<unsigned char>(s[i]) & 0xc0) == 0x80) {
        i++;
    }
    return i;
}

inline size_t prev_char(const std::string& s, size_t i) {
    if (i == 0) {
        return 0;
    }
    i = std::min(i, s.size()) - 1;
    while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xc0) == 0x80) {
        i--;
    }
    return i;
}

// ---- lines and checklists ----------------------------------------------------------------------------------------

constexpr size_t marker_len = 4; // "[ ] "

// The checklist mark at a line's start: -1 none, 0 open, 1 ticked.
inline int check_at(const std::string& s, size_t begin) {
    if (begin + marker_len > s.size()) {
        return -1;
    }
    if (s.compare(begin, marker_len, "[ ] ") == 0) {
        return 0;
    }
    if (s.compare(begin, marker_len, "[x] ") == 0 || s.compare(begin, marker_len, "[X] ") == 0) {
        return 1;
    }
    return -1;
}

// The start and end (the newline or the text's end) of the line holding byte `pos`.
inline size_t line_begin(const std::string& s, size_t pos) {
    pos = std::min(pos, s.size());
    if (pos == 0) {
        return 0;
    }
    const size_t nl = s.rfind('\n', pos - 1);
    return nl == std::string::npos ? 0 : nl + 1;
}

inline size_t line_end(const std::string& s, size_t pos) {
    const size_t nl = s.find('\n', std::min(pos, s.size()));
    return nl == std::string::npos ? s.size() : nl;
}

inline std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t");
    if (a == std::string::npos) {
        return "";
    }
    return s.substr(a, s.find_last_not_of(" \t") - a + 1);
}

// The note's lines as they read: checklist marks taken off, blank lines left out.
inline std::vector<std::string> plain_lines(const std::string& text, size_t most = 3) {
    std::vector<std::string> out;
    for (size_t at = 0; at <= text.size() && out.size() < most;) {
        const size_t end = line_end(text, at);
        const size_t from = check_at(text, at) >= 0 ? at + marker_len : at;
        std::string line = trim(text.substr(from, end - from));
        if (!line.empty()) {
            out.push_back(std::move(line));
        }
        at = end + 1;
    }
    return out;
}

inline std::string title_of(const Note& n) {
    const auto l = plain_lines(n.text, 1);
    return l.empty() ? "" : l[0];
}

inline std::string preview_of(const Note& n) {
    const auto l = plain_lines(n.text, 2);
    return l.size() > 1 ? l[1] : "";
}

// Nothing written in at all (an empty checklist item, ticked or not, counts as written).
inline bool blank(const std::string& text) {
    return text.find_first_not_of(" \t\r\n") == std::string::npos;
}

// ---- text from elsewhere -------------------------------------------------------------------------------------------

// Lines end in '\n' alone here: a file edited on Windows has "\r\n".
inline std::string plain_newlines(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] != '\r') {
            out += s[i];
        } else if (i + 1 >= s.size() || s[i + 1] != '\n') {
            out += '\n';
        }
    }
    return out;
}

// Whether `s` reads as text: valid UTF-8 with no control characters but tabs and line ends.
inline bool is_text(const std::string& s) {
    for (size_t i = 0; i < s.size();) {
        const auto b = static_cast<unsigned char>(s[i]);
        const size_t n = b < 0x80                ? 1
                         : b >= 0xc2 && b < 0xe0 ? 2
                         : b >= 0xe0 && b < 0xf0 ? 3
                         : b >= 0xf0 && b < 0xf5 ? 4
                                                 : 0;
        if (n == 0 || i + n > s.size() || b == 0x7f || (b < 0x20 && b != '\t' && b != '\n' && b != '\r')) {
            return false;
        }
        for (size_t k = 1; k < n; k++) {
            if ((static_cast<unsigned char>(s[i + k]) & 0xc0) != 0x80) {
                return false;
            }
        }
        i += n;
    }
    return true;
}

// A text file put in the folder by hand: all of it is the note. False when it is empty or no text.
inline bool from_plain(std::string file, Note& n) {
    if (file.rfind("\xef\xbb\xbf", 0) == 0) {
        file.erase(0, 3); // a byte order mark
    }
    if (blank(file) || !is_text(file)) {
        return false;
    }
    n.text = plain_newlines(file);
    return true;
}

// ---- dates ---------------------------------------------------------------------------------------------------------

// A day as `language` ("de-DE") writes it: 1. Januar 2026, 1 января 2026, 1 de enero de 2026, 2026年1月1日... `name` is
// the translated month by itself, `month` 0-11; `year` 0 leaves it out.
inline std::string day_text(const std::string& language, int day, int month, const std::string& name, int year) {
    static const char* const ru[] = {"января", "февраля", "марта",    "апреля",  "мая",    "июня",
                                     "июля",   "августа", "сентября", "октября", "ноября", "декабря"};
    static const char* const uk[] = {"січня", "лютого", "березня", "квітня", "травня",    "червня",
                                     "липня", "серпня", "вересня", "жовтня", "листопада", "грудня"};
    static const char* const pl[] = {"stycznia", "lutego",   "marca",    "kwietnia",     "maja",      "czerwca",
                                     "lipca",    "sierpnia", "września", "października", "listopada", "grudnia"};
    const std::string l = language.substr(0, 2), d = std::to_string(day), m = std::to_string(month + 1);
    const std::string y = year ? std::to_string(year) : "", after = year ? " " + y : "";
    if (l == "ja" || l == "zh") {
        return (year ? y + "年" : "") + m + "月" + d + "日";
    }
    if (l == "ko") {
        return (year ? y + "년 " : "") + m + "월 " + d + "일";
    }
    if (l == "vi") {
        return d + " tháng " + m + (year ? ", " + y : "");
    }
    if (l == "ru" || l == "uk" || l == "pl") {
        return d + " " + (l == "ru" ? ru : l == "uk" ? uk : pl)[month] + after;
    }
    if (l == "es" || l == "pt") {
        return d + " de " + name + (year ? " de " + y : "");
    }
    if (l == "fi") {
        return d + ". " + name + "ta" + after; // tammikuuta
    }
    if (l == "de" || l == "da" || l == "nb" || l == "nn") {
        return d + ". " + name + after;
    }
    if (l == "fr" && day == 1) {
        return "1er " + name + after;
    }
    return d + " " + name + after;
}

// ---- the note file -----------------------------------------------------------------------------------------------

inline std::string serialise(const Note& n) {
    char head[160];
    std::snprintf(head, sizeof head, "rgds-note 1\ncreated %lld\nmodified %lld\npinned %d\n\n", n.created, n.modified,
                  n.pinned ? 1 : 0);
    return head + n.text;
}

inline bool parse(const std::string& file, Note& n) {
    if (file.rfind("rgds-note ", 0) != 0) {
        return false;
    }
    size_t at = 0;
    while (at < file.size()) {
        const size_t end = line_end(file, at);
        std::string line = file.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            break;
        }
        long long v = 0;
        if (std::sscanf(line.c_str(), "created %lld", &v) == 1) {
            n.created = v;
        } else if (std::sscanf(line.c_str(), "modified %lld", &v) == 1) {
            n.modified = v;
        } else if (std::sscanf(line.c_str(), "pinned %lld", &v) == 1) {
            n.pinned = v != 0;
        }
    }
    n.text = at < file.size() ? plain_newlines(file.substr(at)) : "";
    return true;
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

// ---- the page: a note's text laid out in rows ----------------------------------------------------------------------
// In the top panel's layout units, y from the page's top. The first line is the title, larger.

constexpr int page_x = 40, page_w = 560;
constexpr int title_size = 28, body_size = 20, title_h = 42, body_h = 30, title_gap = 10, check_indent = 34;

struct Row {
    size_t line = 0;           // the line's first byte (its checklist mark included)
    size_t begin = 0, end = 0; // the text this row shows
    int x = page_x, y = 0, h = body_h, size = body_size;
    int check = -1;    // the line's checklist mark (-1 none, 0 open, 1 ticked)
    bool first = true; // the line's first row (where its box is drawn)
    bool last = true;  // the line's last row
};

struct Layout {
    std::vector<Row> rows;
    int height = 0;
};

// `measure(text, size)` is the font's width of `text` at a baked size.
template <class Measure> Layout lay_out(const std::string& s, Measure measure) {
    Layout out;
    int y = 0;
    bool first_line = true;
    for (size_t at = 0;;) {
        const size_t end = line_end(s, at);
        Row base;
        base.line = at;
        base.check = check_at(s, at);
        const bool title = first_line && base.check < 0;
        base.size = title ? title_size : body_size;
        base.h = title ? title_h : body_h;
        base.x = page_x + (base.check >= 0 ? check_indent : 0);
        const int room = page_w - (base.x - page_x);
        size_t row_start = base.check >= 0 ? at + marker_len : at, i = row_start, last_break = std::string::npos;
        int w = 0;
        bool first_row = true;
        auto push = [&](size_t b, size_t e, bool last) {
            Row r = base;
            r.begin = b, r.end = e, r.y = y, r.last = last, r.first = first_row;
            first_row = false;
            out.rows.push_back(r);
            y += r.h;
        };
        while (i < end) {
            const size_t n = next_char(s, i);
            const int cw = measure(s.substr(i, n - i), base.size);
            if (w + cw > room && i > row_start) {
                const size_t cut = last_break != std::string::npos && last_break > row_start ? last_break : i;
                push(row_start, cut, false);
                row_start = i = cut, w = 0, last_break = std::string::npos;
                continue;
            }
            if (s[i] == ' ') {
                last_break = n;
            }
            w += cw;
            i = n;
        }
        push(row_start, end, true);
        if (title) {
            y += title_gap;
        }
        first_line = false;
        if (end >= s.size()) {
            break;
        }
        at = end + 1;
    }
    out.height = y;
    return out;
}

// The row the caret at byte `pos` is on.
inline int caret_row(const Layout& l, size_t pos) {
    int found = 0;
    for (size_t i = 0; i < l.rows.size(); i++) {
        const Row& r = l.rows[i];
        if ((r.first ? r.line : r.begin) <= pos) {
            found = int(i);
        }
    }
    return found;
}

// The byte in `row` nearest to x (layout units).
template <class Measure> size_t byte_at_x(const std::string& s, const Row& r, double x, Measure measure) {
    size_t best = r.begin;
    double best_d = 1e9;
    const size_t stop = r.last ? r.end : prev_char(s, r.end);
    for (size_t i = r.begin;; i = next_char(s, i)) {
        const double d = std::abs(r.x + measure(s.substr(r.begin, i - r.begin), r.size) - x);
        if (d < best_d) {
            best_d = d, best = i;
        }
        if (i >= stop || i >= s.size()) {
            break;
        }
    }
    return std::max(best, r.begin);
}

} // namespace notes
