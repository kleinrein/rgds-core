// SPDX-License-Identifier: GPL-3.0-or-later
// Flipbook's data: a frame is 256 x 192 palette indexes (0 the paper, 1-8 the inks), a book is an ordered list of
// frames with a name and a speed, and the library is the books in $RGDS_APP_DATA/books/<id>/.
//
// On disk a book is book.ini (name, fps, the frame order as keys) and one small run-length file a frame,
// frames/<key>.fbf, written only when that frame changed. Both are flushed to the card with the version before kept as
// .bak. A frame's file goes only when its frame was deleted by hand (Book::dropped): a book.ini that is damaged or
// behind (a power cut, a full card) is put together again from its .bak and the frame files.
#pragma once
#include "rgds/appkit.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace fb {

namespace fs = std::filesystem;

constexpr int W = 256, H = 192, N = W * H;
constexpr int inks = 8; // palette indexes 1..8
constexpr int max_frames = 400;
constexpr int min_fps = 2, max_fps = 24;

// The paper and the eight inks, 0xRRGGBB.
constexpr uint32_t palette[1 + inks] = {
    0xFBF7EE, // paper
    0x24272F, // charcoal
    0x9AA1AB, // pencil grey
    0xE0474C, // red
    0xF29A2E, // orange
    0xF2CE3A, // yellow
    0x3FA35E, // green
    0x3A7BE6, // blue
    0x8A5CF2, // violet
};

inline const char* ink_name(int i) {
    static const char* names[] = {"Paper", "Charcoal", "Grey", "Red", "Orange", "Yellow", "Green", "Blue", "Violet"};
    return i >= 0 && i <= inks ? names[i] : "";
}

struct Frame {
    std::vector<uint8_t> px = std::vector<uint8_t>(N, 0);
    uint32_t key = 0;
    bool dirty = true; // not on disk as it is
    uint32_t rev = 0;  // counts changes to the pixels (the thumbnails' cache)

    bool blank() const {
        return std::all_of(px.begin(), px.end(), [](uint8_t v) { return v == 0; });
    }
};

// FNV-1a over the pixels (tests, --dump).
inline uint32_t checksum(const std::vector<uint8_t>& px) {
    uint32_t h = 2166136261u;
    for (uint8_t v : px) {
        h = (h ^ v) * 16777619u;
    }
    return h;
}

// ---------------------------------------------------------------------------------------------------------------
// The frame file: "FBF1", u16 width, u16 height, then runs: the run's length - 1 as a LEB128 number and the index.

inline std::vector<uint8_t> encode_frame(const std::vector<uint8_t>& px) {
    std::vector<uint8_t> out = {'F', 'B', 'F', '1', uint8_t(W), uint8_t(W >> 8), uint8_t(H), uint8_t(H >> 8)};
    for (size_t i = 0; i < px.size();) {
        size_t j = i + 1;
        while (j < px.size() && px[j] == px[i]) {
            j++;
        }
        uint32_t n = uint32_t(j - i - 1);
        do {
            out.push_back(uint8_t((n & 0x7F) | (n > 0x7F ? 0x80 : 0)));
            n >>= 7;
        } while (n);
        out.push_back(px[i]);
        i = j;
    }
    return out;
}

inline bool decode_frame(const std::vector<uint8_t>& in, std::vector<uint8_t>& px) {
    if (in.size() < 8 || in[0] != 'F' || in[1] != 'B' || in[2] != 'F' || in[3] != '1') {
        return false;
    }
    if ((in[4] | in[5] << 8) != W || (in[6] | in[7] << 8) != H) {
        return false;
    }
    px.assign(N, 0);
    size_t at = 8, out = 0;
    while (at < in.size() && out < px.size()) {
        uint32_t n = 0;
        int shift = 0;
        while (at < in.size()) {
            const uint8_t b = in[at++];
            n |= uint32_t(b & 0x7F) << shift;
            shift += 7;
            if (!(b & 0x80) || shift > 28) {
                break;
            }
        }
        if (at >= in.size()) {
            return false;
        }
        const uint8_t v = in[at++];
        if (v > inks) {
            return false;
        }
        const size_t run = std::min<size_t>(size_t(n) + 1, px.size() - out);
        std::fill(px.begin() + long(out), px.begin() + long(out + run), v);
        out += run;
    }
    return out == px.size();
}

inline bool read_file(const fs::path& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

// Written to a temporary file and renamed over the old one, so a power cut leaves the old or the new.
inline bool write_file(const fs::path& path, const std::vector<uint8_t>& data) {
    const fs::path tmp = path.string() + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) {
            return false;
        }
        f.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
        f.flush();
        if (!f) {
            return false;
        }
    }
    std::error_code ec;
    fs::rename(tmp, path, ec);
    return !ec;
}

inline bool write_text(const fs::path& path, const std::string& s) {
    return write_file(path, std::vector<uint8_t>(s.begin(), s.end()));
}

// ---------------------------------------------------------------------------------------------------------------
// Drawing on a frame.

// A round nib `size` frame pixels across centred on x, y.
inline void stamp(std::vector<uint8_t>& px, double x, double y, int size, uint8_t v) {
    const double r = size / 2.0;
    const int x0 = int(std::floor(x - r + .5)), y0 = int(std::floor(y - r + .5));
    for (int j = 0; j < size; j++) {
        for (int i = 0; i < size; i++) {
            const double dx = i + .5 - size / 2.0, dy = j + .5 - size / 2.0;
            if (size > 2 && dx * dx + dy * dy > r * r) {
                continue;
            }
            const int px_x = x0 + i, px_y = y0 + j;
            if (px_x >= 0 && px_y >= 0 && px_x < W && px_y < H) {
                px[size_t(px_y) * W + px_x] = v;
            }
        }
    }
}

// A stroke's segment: nibs every half pixel from (x0, y0) to (x1, y1), the first one left out (already stamped).
inline void segment(std::vector<uint8_t>& px, double x0, double y0, double x1, double y1, int size, uint8_t v) {
    const double d = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
    const int steps = std::max(1, int(std::ceil(d * 2)));
    for (int s = 1; s <= steps; s++) {
        const double t = double(s) / steps;
        stamp(px, x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, size, v);
    }
}

// The bucket: the 4-connected region of x, y's index becomes v. Returns the pixels changed.
inline int flood(std::vector<uint8_t>& px, int x, int y, uint8_t v) {
    if (x < 0 || y < 0 || x >= W || y >= H) {
        return 0;
    }
    const uint8_t from = px[size_t(y) * W + x];
    if (from == v) {
        return 0;
    }
    int changed = 0;
    std::vector<std::pair<int, int>> stack = {{x, y}};
    while (!stack.empty()) {
        auto [sx, sy] = stack.back();
        stack.pop_back();
        uint8_t* row = &px[size_t(sy) * W];
        if (row[sx] != from) {
            continue;
        }
        int l = sx, r = sx;
        while (l > 0 && row[l - 1] == from) {
            l--;
        }
        while (r < W - 1 && row[r + 1] == from) {
            r++;
        }
        for (int i = l; i <= r; i++) {
            row[i] = v;
        }
        changed += r - l + 1;
        for (int ny : {sy - 1, sy + 1}) {
            if (ny < 0 || ny >= H) {
                continue;
            }
            const uint8_t* nrow = &px[size_t(ny) * W];
            for (int i = l; i <= r; i++) {
                if (nrow[i] == from && (i == l || nrow[i - 1] != from)) {
                    stack.push_back({i, ny});
                }
            }
        }
    }
    return changed;
}

// ---------------------------------------------------------------------------------------------------------------
// A book.

struct Book {
    std::string id;   // folder name: b1, b2...
    std::string name; // shown
    int fps = 8;
    uint32_t next_key = 1;
    long modified = 0; // seconds since the epoch
    std::vector<Frame> frames;
    bool meta_dirty = true;
    // Only for books listed and not open: the number of frames and the first one.
    int listed_frames = 0;
    std::vector<uint32_t> dropped; // frames deleted since the last save: their files go with it

    int count() const { return frames.empty() ? listed_frames : int(frames.size()); }

    Frame make_frame() {
        Frame f;
        f.key = next_key++;
        meta_dirty = true;
        return f;
    }
};

inline std::string clean_name(std::string s) {
    for (auto& ch : s) {
        if (ch == '\n' || ch == '\r' || ch == '\t' || ch == '/' || ch == '\\') {
            ch = ' ';
        }
    }
    while (!s.empty() && s.back() == ' ') {
        s.pop_back();
    }
    while (!s.empty() && s.front() == ' ') {
        s.erase(s.begin());
    }
    if (s.size() > 40) {
        s.resize(40);
    }
    return s;
}

class Library {
public:
    fs::path root; // $RGDS_APP_DATA/books

    fs::path dir(const std::string& id) const { return root / id; }

    // Every book's book.ini and first frame, newest first.
    std::vector<Book> list() const {
        std::vector<Book> out;
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(root, ec)) {
            if (!e.is_directory()) {
                continue;
            }
            Book b;
            if (read_meta(e.path().filename().string(), b, true)) {
                out.push_back(std::move(b));
            }
        }
        std::sort(out.begin(), out.end(), [](const Book& a, const Book& b) {
            return a.modified != b.modified ? a.modified > b.modified : a.id > b.id;
        });
        return out;
    }

    // One frame's pixels, from its file or the version before; false (and blank) when neither can be read.
    bool read_frame(const std::string& id, uint32_t key, std::vector<uint8_t>& px) const {
        std::vector<uint8_t> bytes;
        const std::string path = frame_path(id, key).string();
        if ((read_file(path, bytes) && decode_frame(bytes, px)) ||
            (read_file(path + ".bak", bytes) && decode_frame(bytes, px))) {
            return true;
        }
        px.assign(N, 0);
        return false;
    }

    // The keys of the frame files that hold something, in the order they were made.
    std::vector<uint32_t> files(const std::string& id) const {
        std::vector<uint32_t> out;
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(dir(id) / "frames", ec)) {
            const std::string n = e.path().filename().string();
            std::error_code size_ec;
            const auto size = fs::file_size(e.path(), size_ec);
            const auto dot = n.find('.');
            const std::string kind = dot == std::string::npos ? "" : n.substr(dot);
            if ((kind == ".fbf" || kind == ".fbf.bak") && !size_ec && size > 8) {
                const long k = std::atol(n.c_str());
                if (k > 0) {
                    out.push_back(uint32_t(k));
                }
            }
        }
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }

    // A book.ini into `b` and `keys`; false when it is missing, cut short or lists no frame.
    static bool parse_ini(const fs::path& path, Book& b, std::vector<uint32_t>& keys) {
        std::vector<uint8_t> bytes;
        if (!read_file(path, bytes)) {
            return false;
        }
        keys.clear();
        bool whole = false; // the frames line, the last one written, with its end
        std::istringstream f(std::string(bytes.begin(), bytes.end()));
        for (std::string line; std::getline(f, line);) {
            const auto eq = line.find('=');
            if (eq == std::string::npos) {
                continue;
            }
            const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
            if (k == "name") {
                b.name = clean_name(v);
            } else if (k == "fps") {
                b.fps = std::clamp(std::atoi(v.c_str()), min_fps, max_fps);
            } else if (k == "next_key") {
                b.next_key = uint32_t(std::max(1L, std::atol(v.c_str())));
            } else if (k == "modified") {
                b.modified = std::atol(v.c_str());
            } else if (k == "frames") {
                whole = !f.eof();
                std::istringstream words(v);
                for (std::string w; std::getline(words, w, ',');) {
                    if (const long key = std::atol(w.c_str()); key > 0) {
                        keys.push_back(uint32_t(key));
                    }
                }
            }
        }
        return whole && !keys.empty();
    }

    // book.ini; with `first`, the first frame too (into frames[0], listed_frames the whole count).
    bool read_meta(const std::string& id, Book& b, bool first, std::vector<uint32_t>* order = nullptr) const {
        b = Book{};
        b.id = id;
        std::vector<uint32_t> keys;
        const std::vector<uint32_t> on_disk = files(id);
        const std::string ini = (dir(id) / "book.ini").string();
        const bool good = parse_ini(ini, b, keys);
        bool from_files = false;
        if (!good) {
            // Damaged: the version before, without the frames deleted since; else every frame file there is.
            Book before;
            if (parse_ini(ini + ".bak", before, keys)) {
                before.id = id;
                b = before;
                keys.erase(
                    std::remove_if(keys.begin(), keys.end(),
                                   [&](uint32_t k) { return !std::binary_search(on_disk.begin(), on_disk.end(), k); }),
                    keys.end());
            } else {
                keys.clear();
            }
            from_files = keys.empty();
            std::error_code ec;
            if (from_files && on_disk.empty() && !fs::exists(ini, ec)) {
                return false; // not a book
            }
        }
        // Frames made after that book.ini was written (its save failed or was cut off) belong at the end.
        const uint32_t next = b.next_key;
        for (uint32_t k : on_disk) {
            if ((from_files || k >= next) && std::find(keys.begin(), keys.end(), k) == keys.end()) {
                keys.push_back(k);
            }
        }
        if (b.name.empty()) {
            b.name = "Flipbook";
        }
        b.listed_frames = int(keys.size());
        for (uint32_t k : keys) {
            b.next_key = std::max(b.next_key, k + 1);
        }
        if (first && !keys.empty()) {
            Frame fr;
            fr.key = keys[0];
            read_frame(id, keys[0], fr.px);
            b.frames.push_back(std::move(fr));
        }
        if (order) {
            *order = keys;
        }
        b.meta_dirty = !good || b.next_key != next;
        return true;
    }

    // The whole book. A frame whose file is missing or damaged comes back blank rather than losing its place, and its
    // file is left alone until something is drawn there.
    bool load(const std::string& id, Book& b) const {
        std::vector<uint32_t> keys;
        if (!read_meta(id, b, false, &keys)) {
            return false;
        }
        b.frames.clear();
        for (uint32_t k : keys) {
            Frame fr;
            fr.key = k;
            fr.dirty = false;
            read_frame(id, k, fr.px);
            b.frames.push_back(std::move(fr));
        }
        b.listed_frames = int(b.frames.size());
        if (b.frames.empty()) {
            b.frames.push_back(b.make_frame());
        }
        return true;
    }

    // Writes what changed: dirty frames, then book.ini (only when every frame it lists is on the card), then removes
    // the files of the frames deleted by hand. False when something could not be written: it stays dirty.
    bool save(Book& b) const {
        std::error_code ec;
        fs::create_directories(dir(b.id) / "frames", ec);
        bool ok = true, any = b.meta_dirty;
        for (auto& f : b.frames) {
            if (!f.dirty) {
                continue;
            }
            any = true;
            const auto bytes = encode_frame(f.px);
            if (rgds::appkit::write_durably(frame_path(b.id, f.key).string(),
                                            std::string(bytes.begin(), bytes.end()))) {
                f.dirty = false;
                b.meta_dirty = true; // until book.ini is written too
            } else {
                ok = false;
            }
        }
        if (!ok) {
            return false;
        }
        if (!any && fs::exists(dir(b.id) / "book.ini", ec)) {
            return true;
        }
        std::ostringstream ini;
        ini << "name=" << b.name << "\nfps=" << b.fps << "\nnext_key=" << b.next_key << "\nmodified=" << b.modified
            << "\nframes=";
        for (size_t i = 0; i < b.frames.size(); i++) {
            ini << (i ? "," : "") << b.frames[i].key;
        }
        ini << "\n";
        if (!rgds::appkit::write_durably((dir(b.id) / "book.ini").string(), ini.str())) {
            return false;
        }
        b.meta_dirty = false;
        for (uint32_t k : b.dropped) {
            // Undo may have brought it back.
            if (std::none_of(b.frames.begin(), b.frames.end(), [k](const Frame& f) { return f.key == k; })) {
                fs::remove(frame_path(b.id, k), ec);
                fs::remove(frame_path(b.id, k).string() + ".bak", ec);
            }
        }
        b.dropped.clear();
        b.listed_frames = int(b.frames.size());
        return true;
    }

    std::string new_id() const {
        int n = 1;
        std::error_code ec;
        while (fs::exists(dir("b" + std::to_string(n)), ec)) {
            n++;
        }
        return "b" + std::to_string(n);
    }

    // "Flipbook 3": the first number no book uses (`base` is the word in the owner's language).
    std::string new_name(const std::vector<Book>& books, const std::string& base = "Flipbook") const {
        for (int n = 1;; n++) {
            const std::string name = base + " " + std::to_string(n);
            if (std::none_of(books.begin(), books.end(), [&](const Book& b) { return b.name == name; })) {
                return name;
            }
        }
    }

    void remove(const std::string& id) const {
        std::error_code ec;
        if (!id.empty()) {
            fs::remove_all(dir(id), ec);
        }
    }

    fs::path frame_path(const std::string& id, uint32_t key) const {
        return dir(id) / "frames" / (std::to_string(key) + ".fbf");
    }
};

} // namespace fb
