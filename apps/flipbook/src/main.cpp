// SPDX-License-Identifier: GPL-3.0-or-later
// Flipbook for RG DS Core: a hand-drawn animation toy across both panels. The bottom panel is the drawing desk (the
// frame being drawn, ghosts of the frames around it, pens, a small palette, the eraser, the bucket, undo, the frame
// buttons); the top panel is the projector (the film looping at its speed; while you draw, the last few frames up to
// the one under your pen looping live; idle, the current frame on a light box with its neighbours; the film strip
// along its foot). When a frame is done it slides up across the hinge into the strip, and the strip follows every
// step between frames, the buttons' or a two-finger swipe on the canvas.
//
//   flipbook                     the app (rgds-appkit: --frames/--shot/--press/--tap as the kit documents)
//   flipbook --script "CMDS"     run commands on the first step (tests): stroke x,y x,y...; fill x,y; tool pen|
//                                eraser|fill; ink N; size N; new; blank; dup; insert; delete; clear; undo; next; prev;
//                                play; stop; fps N; onion N; export; book-new; rename NAME; open ID; library
//   flipbook --dump              no window: print the books in $RGDS_APP_DATA (names, frames, checksums)
#include "book.hpp"
#include "encode.hpp"

#include "rgds/appkit.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace kit = rgds::appkit;
using kit::Box;
using kit::Button;
using kit::Canvas;
using kit::Rgb;
using kit::Screen;

namespace {

// ---- layout (640 x 480 units on each panel) ------------------------------------------------------------------
// Bottom: the canvas, the tools down the right, the palette, the frame buttons and New frame along the foot.
constexpr Box desk_area{16, 16, 512, 384};
constexpr int tool_count = 7; // pen, eraser, bucket, size, undo, play, menu

Box tool_box(int i) {
    return {540, 16 + i * 55, 84, 50};
}

Box swatch_box(int i) {
    return {16 + (i - 1) * 46, 412, 44, 56};
}

constexpr Box prev_button{388, 412, 54, 56};
constexpr Box next_button{446, 412, 54, 56};
constexpr Box new_button{506, 412, 118, 56};
// Top: the stage, an information rail beside it, the film strip and the key hints below.
constexpr Box stage_area{16, 8, 512, 384};
constexpr int rail_x = 540, rail_w = 84;
constexpr int strip_y = 402, thumb_w = 64, thumb_h = 48, strip_pitch = 72, strip_centre = 320 - thumb_w / 2;
constexpr int top_hints_cy = 468;

// The frame in `area` at a whole number of panel pixels to a frame pixel, so every pixel of the drawing is the same
// size: 2x on the RG DS's 640x480 panels, 3x on the Plus's (1.6x layout), centred, starting on a whole panel pixel.
Box frame_box(double k, const Box& area) {
    if (k <= 0) {
        k = 1;
    }
    const int n = std::max(1, int(std::floor(2 * k + 1e-6)));
    const int w = int(std::lround(fb::W * n / k)), h = int(std::lround(fb::H * n / k));
    if (n == 2 && std::abs(k - 1) < 1e-6) {
        return {area.x, area.y, area.w, area.h};
    }
    auto whole = [k](int v) {
        return std::abs(v * k - std::lround(v * k)) < 1e-3;
    };
    int x = area.x + (area.w - w) / 2, y = area.y + (area.h - h) / 2;
    for (int d = 0; d < 8; d++) {
        if (whole(x + d)) {
            x += d;
            break;
        }
        if (whole(x - d)) {
            x -= d;
            break;
        }
    }
    for (int d = 0; d < 8; d++) {
        if (whole(y + d)) {
            y += d;
            break;
        }
        if (whole(y - d)) {
            y -= d;
            break;
        }
    }
    return {x, y, w, h};
}

enum class Tool {
    Pen,
    Eraser,
    Fill
};
enum class Mode {
    Draw,
    Menu,
    Library,
    Keyboard,
    Confirm,
    Export
};

enum Widget {
    WNone = -1,
    WTool0 = 0,
    WSwatch1 = 10,
    WPrev = 30,
    WNext = 31,
    WNew = 32
};

constexpr int pen_sizes[3] = {1, 3, 7};
constexpr int eraser_sizes[3] = {4, 9, 18};
constexpr int fps_steps[] = {2, 3, 4, 5, 6, 8, 10, 12, 15, 18, 20, 24};

Rgb rgb(uint32_t v) {
    return Rgb::hex(v);
}

// ---- glyphs: 12 x 12 silhouettes in the system's pixel-icon manner ----------------------------------------------
enum class Glyph {
    Pen,
    Eraser,
    Fill,
    Undo,
    Play,
    Stop,
    Plus,
    Menu,
    Back
};

const char* glyph_art(Glyph g) {
    switch (g) {
    case Glyph::Pen:
        return "........###."
               ".......#####"
               "......#####."
               ".....#####.."
               "....#####..."
               "...#####...."
               "..#####....."
               ".#.###......"
               ".##.#......."
               ".###........"
               "##.........."
               "............";
    case Glyph::Eraser:
        return "............"
               "......####.."
               ".....######."
               "....########"
               "...#.######."
               "..#...####.."
               ".#.....##..."
               "#.....#....."
               ".#...#......"
               "..###......."
               "............"
               "....########";
    case Glyph::Fill:
        return "...##......."
               "..#..#......"
               "..#..#......"
               ".########..."
               "##########.."
               "##########.#"
               ".########..#"
               "..######..##"
               "...####...##"
               "....##......"
               "............"
               "............";
    case Glyph::Undo:
        return "............"
               "...#........"
               "..##........"
               ".#########.."
               "..##......#."
               "...#.......#"
               "...........#"
               "...........#"
               "..........#."
               "....######.."
               "............"
               "............";
    case Glyph::Play:
        return "............"
               "..#........."
               "..###......."
               "..#####....."
               "..#######..."
               "..#########."
               "..#########."
               "..#######..."
               "..#####....."
               "..###......."
               "..#........."
               "............";
    case Glyph::Stop:
        return "............"
               "..###..###.."
               "..###..###.."
               "..###..###.."
               "..###..###.."
               "..###..###.."
               "..###..###.."
               "..###..###.."
               "..###..###.."
               "..###..###.."
               "..###..###.."
               "............";
    case Glyph::Plus:
        return "............"
               ".....##....."
               ".....##....."
               ".....##....."
               ".....##....."
               ".##########."
               ".##########."
               ".....##....."
               ".....##....."
               ".....##....."
               ".....##....."
               "............";
    case Glyph::Menu:
        return "............"
               "............"
               ".##########."
               ".##########."
               "............"
               ".##########."
               ".##########."
               "............"
               ".##########."
               ".##########."
               "............"
               "............";
    case Glyph::Back:
        return "............"
               "............"
               "....#......."
               "...##......."
               "..#########."
               ".##########."
               "..#########."
               "...##......."
               "....#......."
               "............"
               "............"
               "............";
    }
    return "";
}

void draw_glyph(Canvas& c, Glyph g, int cx, int cy, int size, Rgb ink, int alpha = 255, bool mirror = false) {
    const char* art = glyph_art(g);
    // Whole panel pixels a cell, so the steps are even on the RG DS Plus's 1.6x panels too.
    const int cell = std::max(1, int(size * c.scale() / 12)), x0 = c.to_px(cx) - cell * 6, y0 = c.to_px(cy) - cell * 6;
    for (int j = 0; j < 12; j++) {
        for (int i = 0; i < 12; i++) {
            if (art[j * 12 + (mirror ? 11 - i : i)] == '#') {
                for (int y = 0; y < cell; y++) {
                    for (int x = 0; x < cell; x++) {
                        c.put_px(x0 + i * cell + x, y0 + j * cell + y, ink, alpha);
                    }
                }
            }
        }
    }
}

// ---- frames on a canvas -----------------------------------------------------------------------------------------
struct Ghosts {
    const std::vector<uint8_t>* before = nullptr;
    const std::vector<uint8_t>* after = nullptr;
};

uint32_t px_of(Rgb c) {
    return c.px();
}

// A pixel rectangle of a canvas, [x0, x1) x [y0, y1).
struct Clip {
    int x0 = 0, y0 = 0, x1 = 1 << 30, y1 = 1 << 30;
};

// A frame into a layout box at the panel's own pixels: nearest when it is drawn larger, an average of each block of
// frame pixels when smaller (thumbnails keep their thin lines). Ghosts of the frames around show where it is paper.
// `clip` limits the work to part of the box (a stroke repaints only what it touched).
void paint_frame(Canvas& c, const Box& b, const std::vector<uint8_t>& px, Ghosts g = {}, int alpha = 255,
                 Clip clip = {}) {
    static uint32_t colour[1 + fb::inks], before = 0, after = 0;
    static bool ready = false;
    if (!ready) {
        for (int i = 0; i <= fb::inks; i++) {
            colour[i] = px_of(rgb(fb::palette[i]));
        }
        const Rgb paper = rgb(fb::palette[0]);
        before = px_of(play::mix(paper, Rgb{70, 120, 220}, 78));
        after = px_of(play::mix(paper, Rgb{232, 120, 60}, 70));
        ready = true;
    }
    auto at = [&](size_t i) -> uint32_t {
        if (px[i]) {
            return colour[px[i]];
        }
        if (g.before && (*g.before)[i]) {
            return before;
        }
        if (g.after && (*g.after)[i]) {
            return after;
        }
        return colour[0];
    };
    const int x0 = c.to_px(b.x), y0 = c.to_px(b.y), x1 = c.to_px(b.x + b.w), y1 = c.to_px(b.y + b.h);
    const int dw = x1 - x0, dh = y1 - y0;
    if (dw <= 0 || dh <= 0) {
        return;
    }
    const int cx0 = std::max({0, x0, clip.x0}), cy0 = std::max({0, y0, clip.y0}),
              cx1 = std::min({c.pixel_w(), x1, clip.x1}), cy1 = std::min({c.pixel_h(), y1, clip.y1});
    if (cx1 <= cx0 || cy1 <= cy0) {
        return;
    }
    std::vector<int> sx0(size_t(dw) + 1), sx1(size_t(dw) + 1);
    for (int x = 0; x < dw; x++) {
        sx0[size_t(x)] = int(int64_t(x) * fb::W / dw);
        sx1[size_t(x)] = std::max(sx0[size_t(x)] + 1, int(int64_t(x + 1) * fb::W / dw));
    }
    uint32_t* data = c.data();
    for (int y = cy0; y < cy1; y++) {
        const int sy0 = int(int64_t(y - y0) * fb::H / dh),
                  sy1 = std::max(sy0 + 1, int(int64_t(y - y0 + 1) * fb::H / dh));
        uint32_t* row = data + size_t(y) * size_t(c.pixel_w());
        for (int x = cx0; x < cx1; x++) {
            const int a0 = sx0[size_t(x - x0)], a1 = sx1[size_t(x - x0)];
            uint32_t v;
            if (a1 - a0 == 1 && sy1 - sy0 == 1) {
                v = at(size_t(sy0) * fb::W + size_t(a0));
            } else {
                uint32_t r = 0, gg = 0, bb = 0, n = 0;
                for (int sy = sy0; sy < sy1; sy++) {
                    for (int sx = a0; sx < a1; sx++) {
                        const uint32_t p = at(size_t(sy) * fb::W + size_t(sx));
                        r += p & 0xFF, gg += (p >> 8) & 0xFF, bb += (p >> 16) & 0xFF, n++;
                    }
                }
                // Ink wins a little over paper, so one-pixel lines stay visible in a thumbnail.
                v = (r / n) | ((gg / n) << 8) | ((bb / n) << 16) | 0xFF000000u;
                if (n > 1) {
                    uint32_t darkest = 0xFFFFFFFFu, lum = 0xFFFFFFFFu;
                    for (int sy = sy0; sy < sy1; sy++) {
                        for (int sx = a0; sx < a1; sx++) {
                            const uint32_t p = at(size_t(sy) * fb::W + size_t(sx));
                            const uint32_t l = (p & 0xFF) * 3 + ((p >> 8) & 0xFF) * 6 + ((p >> 16) & 0xFF);
                            if (l < lum) {
                                lum = l, darkest = p;
                            }
                        }
                    }
                    const Rgb avg = Rgb::from_px(v), dark = Rgb::from_px(darkest);
                    v = play::mix(avg, dark, 110).px();
                }
            }
            if (alpha >= 255) {
                row[x] = v;
            } else {
                const Rgb under = Rgb::from_px(row[x]);
                row[x] = play::mix(under, Rgb::from_px(v), alpha * 256 / 255).px();
            }
        }
    }
}

// A sheet of paper: its shadow (none when `shadow` < 0: drawn once beneath already), the picture, a thin rim.
void paper(Canvas& c, const kit::Look& l, const Box& b, const std::vector<uint8_t>& px, Ghosts g = {}, int shadow = 6) {
    if (shadow >= 0) {
        play::soft_round(c, b.x - 2, b.y + shadow - 2, b.w + 4, b.h + 4, 6, l.shadow(), l.dark ? 110 : 40);
    }
    paint_frame(c, b, px, g);
    const Rgb rim = l.dark ? Rgb{0, 0, 0} : play::mix(rgb(fb::palette[0]), Rgb{60, 50, 40}, 60);
    c.fill_rect(b.x, b.y, b.w, 1, rim, 120);
    c.fill_rect(b.x, b.y + b.h - 1, b.w, 1, rim, 120);
    c.fill_rect(b.x, b.y, 1, b.h, rim, 120);
    c.fill_rect(b.x + b.w - 1, b.y, 1, b.h, rim, 120);
}

std::string stamp_now() {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y%m%d-%H%M%S", &tm);
    return buf;
}

// A translated template with {0}, {1}... filled in.
std::string fill(std::string s, const std::vector<std::string>& with) {
    for (size_t i = 0; i < with.size(); i++) {
        const std::string key = "{" + std::to_string(i) + "}";
        for (size_t at = s.find(key); at != std::string::npos; at = s.find(key, at + with[i].size())) {
            s.replace(at, key.size(), with[i]);
        }
    }
    return s;
}

// key=value lines of a small ini file ("" for a key that is not there).
std::map<std::string, std::string> read_ini(const fb::fs::path& path) {
    std::map<std::string, std::string> out;
    std::ifstream f(path);
    for (std::string line; std::getline(f, line);) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const auto eq = line.find('=');
        if (eq != std::string::npos && !line.empty() && line[0] != '#') {
            out[line.substr(0, eq)] = line.substr(eq + 1);
        }
    }
    return out;
}

// The owner's userdata ($RGDS_DATA), "" outside RG DS Core.
fb::fs::path userdata() {
    const char* d = std::getenv("RGDS_DATA");
    return d && *d ? fb::fs::path(d) : fb::fs::path();
}

// System > Date format (system.ini beside the owner's preferences): 0 DD/MM, 1 MM/DD, 2 DD.MM, 3 YYYY-MM-DD,
// 4 DD-MM-YYYY.
int date_format() {
    if (userdata().empty()) {
        return 0;
    }
    const auto ini = read_ini(userdata() / "system.ini");
    const auto it = ini.find("date_format");
    return it == ini.end() ? 0 : std::clamp(std::atoi(it->second.c_str()), 0, 4);
}

// "05 Mar 2026" (or "Mar 05, 2026", "2026-03-05" as the owner writes dates), in the owner's language.
std::string date_of(long when) {
    if (when <= 0) {
        return "";
    }
    const std::time_t t = std::time_t(when);
    std::tm tm{};
    localtime_r(&t, &tm);
    static const int order = date_format();
    if (order == 3) {
        char b[16];
        std::snprintf(b, sizeof b, "%04d-%02d-%02d", 1900 + tm.tm_year, tm.tm_mon + 1, tm.tm_mday);
        return b;
    }
    static const char* months[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                     "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    char day[8];
    std::snprintf(day, sizeof day, "%02d", tm.tm_mday);
    std::string s = kit::tr(order == 1 ? "{month} {day}, {year}" : "{day} {month} {year}");
    for (const auto& [key, value] : {std::pair<std::string, std::string>{"{day}", day},
                                     {"{month}", kit::tr(months[tm.tm_mon])},
                                     {"{year}", std::to_string(1900 + tm.tm_year)}}) {
        if (const size_t at = s.find(key); at != std::string::npos) {
            s.replace(at, key.size(), value);
        }
    }
    return s;
}

// The Album the launcher shows (src/launcher/album_screen.hpp, runtime/screenshots.py): <player>/screenshots/<key>/,
// the player being the active profile's folder when profiles are in use. Outside RG DS Core (a Mac, tests) an
// "album" folder in the app's own data stands in.
fb::fs::path album_folder(const std::string& app_data) {
    const fb::fs::path data = userdata();
    if (data.empty()) {
        return fb::fs::path(app_data) / "album" / "flipbook";
    }
    fb::fs::path player = data;
    std::ifstream active(data / "profiles" / "active");
    std::string id;
    if (active && std::getline(active, id) && !id.empty() && id.find('/') == std::string::npos &&
        fb::fs::is_directory(data / "profiles" / id)) {
        player = data / "profiles" / id;
    }
    return player / "screenshots" / "flipbook";
}

// The frame menu's buttons.
constexpr int menu_cols = 3, menu_rows = 4, menu_items = menu_cols * menu_rows;

constexpr int lib_row_h = 84, lib_top = 60, lib_view = 344;

Box lib_row(int i, double scroll) {
    return {16, lib_top + 4 + int(std::lround(i * lib_row_h - scroll)), 608, 76};
}

Box lib_action(int i) {
    return {16 + i * 154, 412, 146, 56};
}

// ---- the export, on a thread of its own -------------------------------------------------------------------------
// Everything it needs is copied in, so the desk stays free while it runs: the GIF is written a frame at a time
// (each 2x, as the panels show it), then the Album's picture and thumbnail.
struct ExportJob {
    std::vector<std::vector<uint8_t>> frames;
    int fps = 8;
    std::string stem; // "20261201-093136"
    fb::fs::path album;
    std::atomic<int> done{0}; // frames written
    std::atomic<bool> cancel{false}, finished{false}, ok{false};
    std::vector<fb::fs::path> made;

    void run() {
        ok = work();
        if (!ok) {
            for (const auto& p : made) {
                std::error_code ec;
                fb::fs::remove(p, ec);
            }
        }
        finished = true;
    }

    bool write(const fb::fs::path& path, const std::vector<uint8_t>& data) {
        if (cancel) {
            return false;
        }
        made.push_back(path);
        return fb::write_file(path, data);
    }

    bool work() {
        std::error_code ec;
        fb::fs::create_directories(album, ec);
        // The album's own title for this folder (album.ini), once.
        if (!fb::fs::exists(album / "album.ini")) {
            fb::write_text(album / "album.ini", "title=Flipbook\n");
        }
        std::vector<uint32_t> colours(std::begin(fb::palette), std::end(fb::palette));
        // The GIF, streamed.
        const fb::fs::path gif = album / (stem + ".gif"), part = album / (stem + ".gif.part");
        {
            FILE* f = std::fopen(part.c_str(), "wb");
            if (!f) {
                return false;
            }
            made.push_back(part);
            fb::GifStream stream(fb::W * 2, fb::H * 2, colours);
            auto put = [&](const std::vector<uint8_t>& b) {
                return std::fwrite(b.data(), 1, b.size(), f) == b.size();
            };
            bool good = put(stream.header());
            std::vector<uint8_t> big(size_t(fb::N) * 4);
            for (size_t i = 0; good && i < frames.size(); i++) {
                if (cancel) {
                    good = false;
                }
                const auto& px = frames[i];
                for (int y = 0; y < fb::H * 2; y++) {
                    const uint8_t* src = px.data() + size_t(y / 2) * fb::W;
                    uint8_t* dst = big.data() + size_t(y) * fb::W * 2;
                    for (int x = 0; x < fb::W; x++) {
                        dst[2 * x] = dst[2 * x + 1] = src[x];
                    }
                }
                good = good && put(stream.frame(big, fb::gif_delay(int(i), fps)));
                done = int(i) + 1;
            }
            good = good && put(fb::GifStream::trailer());
            good = std::fflush(f) == 0 && good;
            std::fclose(f);
            if (!good) {
                return false;
            }
            fb::fs::rename(part, gif, ec);
            if (ec) {
                return false;
            }
            made.push_back(gif);
        }
        const int n = int(frames.size()), gap = 8;
        // The Album's picture: up to 24 frames spread over the film in a sheet of six across (truecolour, as the
        // Album reads), and its thumbnail.
        {
            const int shown = std::min(n, 24), pc = std::min(shown, 6), pr = (shown + pc - 1) / pc;
            const int pw = pc * fb::W + (pc + 1) * gap, ph = pr * fb::H + (pr + 1) * gap;
            std::vector<uint32_t> rgb(size_t(pw) * size_t(ph), 0xD8D2C6);
            for (int k = 0; k < shown; k++) {
                const auto& px = frames[size_t(shown == n ? k : k * (n - 1) / std::max(1, shown - 1))];
                const int ox = gap + (k % pc) * (fb::W + gap), oy = gap + (k / pc) * (fb::H + gap);
                for (int y = 0; y < fb::H; y++) {
                    for (int x = 0; x < fb::W; x++) {
                        rgb[size_t(oy + y) * size_t(pw) + size_t(ox + x)] = fb::palette[px[size_t(y) * fb::W + x]];
                    }
                }
            }
            const int tw = 160, th = std::max(1, ph * tw / pw);
            std::vector<uint32_t> thumb(size_t(tw) * size_t(th));
            for (int y = 0; y < th; y++) {
                for (int x = 0; x < tw; x++) {
                    // A box average of the picture under each thumbnail pixel.
                    const int x0 = x * pw / tw, x1 = std::max(x0 + 1, (x + 1) * pw / tw);
                    const int y0 = y * ph / th, y1 = std::max(y0 + 1, (y + 1) * ph / th);
                    uint32_t r = 0, g = 0, b = 0, c = 0;
                    for (int yy = y0; yy < y1; yy++) {
                        for (int xx = x0; xx < x1; xx++) {
                            const uint32_t v = rgb[size_t(yy) * size_t(pw) + size_t(xx)];
                            r += v >> 16 & 0xFF, g += v >> 8 & 0xFF, b += v & 0xFF, c++;
                        }
                    }
                    thumb[size_t(y) * size_t(tw) + size_t(x)] = (r / c) << 16 | (g / c) << 8 | (b / c);
                }
            }
            if (!write(album / (stem + ".thumb.bmp"), fb::encode_bmp(thumb, tw, th))) {
                return false;
            }
            if (!write(album / (stem + ".png"), fb::encode_png_rgb(rgb, pw, ph, &cancel))) {
                return false;
            }
        }
        return !cancel;
    }
};

// =================================================================================================================

class Flipbook : public kit::App {
    Box menu_item_box(int i) const {
        const int col = i % menu_cols, row = i / menu_cols, w = 186, h = 80;
        const int y = 82 + row * (h + 14);
        return world_box({32 + col * (w + 9), y, w, h}, {32 + col * (w + 9), y + (col == 1 ? -6 : 4), w, h},
                         {30 + col * 195, y - 3, 190, h + 6});
    }

public:
    std::string script;

    // Quitting (Home) in the middle of an export stops it and leaves no half-written files.
    ~Flipbook() override {
        started_ = false;
        finish_export(true);
    }

    void load(const kit::Store& s) override {
        lib_.root = fb::fs::path(data_dir()) / "books";
        std::error_code ec;
        fb::fs::create_directories(lib_.root, ec);
        tool_ = Tool(std::clamp(int(s.integer("tool", 0)), 0, 2));
        ink_ = std::clamp(int(s.integer("ink", 1)), 1, fb::inks);
        size_ = std::clamp(int(s.integer("size", 1)), 0, 2);
        onion_ = std::clamp(int(s.integer("onion", 1)), 0, 2);
        // A new frame is blank with the last one as a ghost beneath (the flipbook way); an owner who had A copy the
        // frame before keeps that.
        copies_ = s.integer("copies", 0) != 0;
        const std::string id = s.get("book");
        if (id.empty() || !lib_.load(id, book_)) {
            auto books = lib_.list();
            if (books.empty() || !lib_.load(books.front().id, book_)) {
                create_book(books);
            }
        }
        cur_ = std::clamp(int(s.integer("frame", 0)), 0, int(book_.frames.size()) - 1);
        strip_pos_ = cur_;
        resume_playing_ = s.integer("playing", 0) != 0 && count() > 1;
    }

    void save(kit::Store& s) const override {
        s.set("book", book_.id);
        s.set("frame", cur_);
        s.set("tool", int(tool_));
        s.set("ink", ink_);
        s.set("size", size_);
        s.set("onion", onion_);
        s.set("copies", copies_);
        s.set("playing", playing_);
        s.set("play_ticks", long(play_ticks_));
        if (painting_ && !closing()) {
            save_after_stroke_ = true; // the card can take a moment, which would show in the line
        } else if (!lib_.save(book_) && !closing()) {
            const_cast<Flipbook*>(this)->save_trouble();
        }
    }

    void update(const kit::Input& in, double dt) override {
        if (!started_) {
            started_ = true;
            last_input_ = now();
            if (resume_playing_) {
                play();
            }
        }
        if (!script.empty()) {
            run_script(script);
            script.clear();
        }
        if (in.any() || in.touch.down || in.touch.ended) {
            last_input_ = now();
        }
        if (save_after_stroke_ && !painting_) {
            save_after_stroke_ = false;
            save_soon();
        }
        if (retry_) {
            if (int32_t(now() - retry_at_) >= 0) {
                retry_ = false;
                if (keep_book()) {
                    toast(tr("Saved"), 1);
                }
            } else {
                wake_in(int(retry_at_ - now()));
            }
        }
        switch (mode_) {
        case Mode::Draw:
            draw_input(in);
            break;
        case Mode::Menu:
            menu_input(in);
            break;
        case Mode::Library:
            library_input(in);
            break;
        case Mode::Keyboard:
            keyboard_input(in);
            break;
        case Mode::Confirm:
            confirm_input(in);
            break;
        case Mode::Export:
            export_input(in);
            break;
        }
        tick_export();
        tick_playback();
        tick_preview();
        motion(dt);
    }

    void draw_top(Canvas& c) override;
    void draw_bottom(Canvas& c) override;

private:
    fb::Library lib_;
    mutable fb::Book book_;
    int cur_ = 0;
    Tool tool_ = Tool::Pen;
    int ink_ = 1, size_ = 1, onion_ = 1;
    bool copies_ = false;
    Mode mode_ = Mode::Draw;
    bool started_ = false, resume_playing_ = false;
    uint32_t last_input_ = 0;
    // The card did not take the book: said once, tried again every ten seconds.
    bool save_failed_ = false, retry_ = false;
    mutable bool save_after_stroke_ = false; // a save came due while a line was drawn
    uint32_t retry_at_ = 0;
    double scale_ = 1; // the panels' layout scale (1.6 on the Plus), from the last canvas drawn
    // Playback.
    bool playing_ = false;
    int play_i_ = 0;
    uint32_t play_due_ = 0;
    long play_ticks_ = 0;
    // The live loop on the top panel while drawing: the last few frames up to the current one.
    int preview_i_ = 0;
    uint32_t preview_due_ = 0;
    bool previewing_ = false;
    static constexpr uint32_t preview_idle_ms = 20000; // after this long untouched, the light box instead
    // A stroke under the finger.
    bool painting_ = false, filling_ = false; // filling_: the bucket pours when the finger lifts
    int64_t stroke_finger_ = 0;
    double last_fx_ = 0, last_fy_ = 0;
    int pressed_ = WNone; // a button held under the finger
    // Two fingers on the canvas step between frames.
    bool two_ = false;
    double two_x_ = 0;

    // Undo.
    struct Undo {
        enum Kind {
            Paint,
            Add,
            Remove
        } kind = Paint;

        uint32_t key = 0;
        int index = 0;
        std::vector<uint8_t> px;
    };

    std::vector<Undo> undo_;
    static constexpr size_t undo_cap = 32;
    uint32_t revs_ = 0;
    // The desk drawn once and kept: a stroke repaints only the part of the paper it touched.
    mutable Canvas desk_;
    bool desk_stale_ = true;
    int dirty_x0_ = fb::W, dirty_y0_ = fb::H, dirty_x1_ = -1, dirty_y1_ = -1; // frame pixels a stroke changed

    struct DeskKey {
        float scale = 0;
        bool dark = false;
        uint32_t accent = 0;

        bool operator!=(const DeskKey& o) const { return scale != o.scale || dark != o.dark || accent != o.accent; }
    } desk_key_;

    // Thumbnails for the strip and the library, kept until their frame changes.
    struct Thumb {
        uint32_t rev = 0;
        Canvas pic;
    };

    mutable std::map<uint32_t, Thumb> thumbs_;
    // The top panel's ground and the stage's soft shadow, drawn once (the shadow costs more than the picture).
    mutable Canvas top_base_;
    mutable DeskKey top_key_;
    mutable float thumbs_scale_ = 0;
    // Motion.
    double strip_pos_ = 0;
    std::vector<uint32_t> hidden_keys_; // frames flying to the strip: their slots wait empty
    bool stage_hidden_ = false;
    // Menu.
    int menu_focus_ = 0;
    bool menu_focus_shown_ = false;
    // Library.
    std::vector<fb::Book> books_;
    int lib_sel_ = 0;
    kit::Scroller lib_list_;
    bool lib_touching_ = false;
    // Keyboard.
    kit::Keyboard kb_; // the kit's: the launcher's keys and look
    std::string kb_book_;
    // Confirm.
    std::string confirm_id_, confirm_name_;
    // Export.
    std::unique_ptr<ExportJob> job_;
    std::thread worker_;
    int export_shown_ = -1;
    std::string last_export_;

    Box canvas_box() const { return frame_box(scale_, desk_area); }

    Box stage_box() const { return frame_box(scale_, stage_area); }

    const fb::Frame& frame() const { return book_.frames[size_t(cur_)]; }

    fb::Frame& frame() { return book_.frames[size_t(cur_)]; }

    int count() const { return int(book_.frames.size()); }

    int nib() const { return tool_ == Tool::Eraser ? eraser_sizes[size_] : pen_sizes[size_]; }

    int fps_index() const {
        int best = 0;
        for (int i = 0; i < int(std::size(fps_steps)); i++) {
            if (std::abs(fps_steps[i] - book_.fps) < std::abs(fps_steps[best] - book_.fps)) {
                best = i;
            }
        }
        return best;
    }

    uint32_t period() const { return uint32_t(std::lround(1000.0 / book_.fps)); }

    // Everything but a stroke's own pixels redraws through here: the desk is drawn afresh.
    void refresh() {
        desk_stale_ = true;
        redraw();
    }

    void refresh(Screen s) {
        if (s == Screen::Bottom) {
            desk_stale_ = true;
        }
        redraw(s);
    }

    void touched(fb::Frame& f) {
        f.dirty = true;
        f.rev = ++revs_;
    }

    void changed() {
        book_.modified = long(std::time(nullptr));
        book_.meta_dirty = true;
        save_soon();
    }

    void push_undo(Undo u) {
        undo_.push_back(std::move(u));
        if (undo_.size() > undo_cap) {
            undo_.erase(undo_.begin());
        }
    }

    // ---- books ------------------------------------------------------------------------------------------------
    void save_trouble() {
        if (!save_failed_) {
            toast(tr("Could not save"), 3);
            haptic(Haptic::Error);
        }
        save_failed_ = retry_ = true;
        retry_at_ = now() + 10000;
        wake_in(10000);
    }

    // Saves the open book now; false (and says so) when the card did not take it: it must then stay open.
    bool keep_book() {
        if (!lib_.save(book_)) {
            save_trouble();
            return false;
        }
        save_failed_ = retry_ = false;
        return true;
    }

    void create_book(const std::vector<fb::Book>& books) {
        book_ = fb::Book{};
        book_.id = lib_.new_id();
        book_.name = lib_.new_name(books, tr("Flipbook"));
        book_.modified = long(std::time(nullptr));
        book_.frames.push_back(book_.make_frame());
        lib_.save(book_);
        cur_ = 0;
        strip_pos_ = 0;
        undo_.clear();
        thumbs_.clear();
    }

    void open_book(const std::string& id) {
        if (id == book_.id) {
            return;
        }
        if (!keep_book()) {
            return;
        }
        fb::Book b;
        if (!lib_.load(id, b)) {
            toast(tr("That flipbook could not be read"), 3);
            return;
        }
        book_ = std::move(b);
        cur_ = 0;
        strip_pos_ = 0;
        undo_.clear();
        thumbs_.clear();
        stop();
        save_soon();
    }

    void refresh_books() {
        keep_book();
        books_ = lib_.list();
        lib_sel_ = std::clamp(lib_sel_, 0, std::max(0, int(books_.size()) - 1));
        lib_list_.max = std::max(0, int(books_.size()) * lib_row_h + 8 - lib_view);
    }

    // ---- frames -----------------------------------------------------------------------------------------------
    // A new frame after the current one (a copy of it, or blank). The finished frame slides up into the strip.
    void add_frame(bool copy) {
        if (count() >= fb::max_frames) {
            toast(fill(tr("This flipbook is full ({0} frames)"), {std::to_string(fb::max_frames)}), 2);
            haptic(Haptic::Error);
            return;
        }
        fb::Frame f = book_.make_frame();
        if (copy) {
            f.px = frame().px;
        }
        f.rev = ++revs_;
        const int finished = cur_;
        auto picture = std::make_shared<std::vector<uint8_t>>(frame().px);
        const uint32_t finished_key = frame().key;
        push_undo({Undo::Add, f.key, cur_ + 1, {}});
        book_.frames.insert(book_.frames.begin() + cur_ + 1, std::move(f));
        cur_++;
        changed();
        haptic(Haptic::Select);
        // The finished frame lands left of the new one once the strip has moved on.
        kit::Flight fl;
        fl.from_screen = Screen::Bottom;
        fl.from = canvas_box();
        fl.to_screen = Screen::Top;
        fl.to = {std::clamp(strip_centre + (finished - (playing_ ? play_i_ : cur_)) * strip_pitch, -thumb_w, 640),
                 strip_y, thumb_w, thumb_h};
        fl.seconds = .5;
        fl.arc = -30;
        hidden_keys_.push_back(finished_key);
        fl.draw = [this, picture](Canvas& c, const Box& at, double t) {
            const auto& l = look();
            play::soft_round(c, at.x - 2, at.y + 6, at.w + 4, at.h + 4, 6, l.shadow(),
                             int((l.dark ? 120 : 50) * (1 - t * .6)));
            paint_frame(c, at, *picture);
            c.fill_rect(at.x, at.y, at.w, 2, l.accent);
            c.fill_rect(at.x, at.y + at.h - 2, at.w, 2, l.accent);
            c.fill_rect(at.x, at.y, 2, at.h, l.accent);
            c.fill_rect(at.x + at.w - 2, at.y, 2, at.h, l.accent);
        };
        fl.landed = [this, finished_key] {
            hidden_keys_.erase(std::remove(hidden_keys_.begin(), hidden_keys_.end(), finished_key), hidden_keys_.end());
            haptic(Haptic::Tick);
            redraw(Screen::Top);
        };
        fly(fl);
        refresh();
    }

    void insert_before() {
        if (count() >= fb::max_frames) {
            return add_frame(false);
        }
        fb::Frame f = book_.make_frame();
        f.rev = ++revs_;
        push_undo({Undo::Add, f.key, cur_, {}});
        book_.frames.insert(book_.frames.begin() + cur_, std::move(f));
        strip_pos_ += 1; // the strip slides right under the new frame
        changed();
        haptic(Haptic::Select);
        refresh();
    }

    void delete_frame() {
        if (count() == 1) {
            toast(tr("The only frame stays: clear it instead"), 0);
            haptic(Haptic::Edge);
            return;
        }
        push_undo({Undo::Remove, frame().key, cur_, frame().px});
        book_.dropped.push_back(frame().key);
        book_.frames.erase(book_.frames.begin() + cur_);
        cur_ = std::min(cur_, count() - 1);
        if (play_i_ >= count()) {
            play_i_ = 0;
        }
        changed();
        haptic(Haptic::Back);
        toast(tr("Frame deleted. B brings it back"), 0);
        refresh();
    }

    void clear_frame() {
        if (frame().blank()) {
            return;
        }
        push_undo({Undo::Paint, frame().key, cur_, frame().px});
        std::fill(frame().px.begin(), frame().px.end(), 0);
        touched(frame());
        changed();
        haptic(Haptic::Back);
        refresh();
    }

    void go(int index) {
        index = std::clamp(index, 0, count() - 1);
        if (index == cur_) {
            haptic(Haptic::Edge);
            return;
        }
        cur_ = index;
        preview_i_ = 0;
        haptic(Haptic::Tick);
        save_soon();
        refresh();
    }

    int find_key(uint32_t key) const {
        for (int i = 0; i < count(); i++) {
            if (book_.frames[size_t(i)].key == key) {
                return i;
            }
        }
        return -1;
    }

    void do_undo() {
        if (undo_.empty()) {
            haptic(Haptic::Edge);
            toast(tr("Nothing to undo"), 0);
            return;
        }
        Undo u = std::move(undo_.back());
        undo_.pop_back();
        const int at = find_key(u.key);
        if (u.kind == Undo::Paint && at >= 0) {
            book_.frames[size_t(at)].px = std::move(u.px);
            touched(book_.frames[size_t(at)]);
            cur_ = at;
        } else if (u.kind == Undo::Add && at >= 0 && count() > 1) {
            book_.dropped.push_back(u.key);
            book_.frames.erase(book_.frames.begin() + at);
            cur_ = std::clamp(at - 1, 0, count() - 1);
        } else if (u.kind == Undo::Remove && at < 0) {
            fb::Frame f;
            f.key = u.key;
            f.px = std::move(u.px);
            f.rev = ++revs_;
            const int index = std::clamp(u.index, 0, count());
            book_.frames.insert(book_.frames.begin() + index, std::move(f));
            cur_ = index;
        }
        if (play_i_ >= count()) {
            play_i_ = 0;
        }
        changed();
        haptic(Haptic::Back);
        refresh();
    }

    // ---- drawing ----------------------------------------------------------------------------------------------
    bool in_canvas(double x, double y) const { return canvas_box().contains(int(x), int(y)); }

    double fx(double x) const { return (x - canvas_box().x) * fb::W / canvas_box().w; }

    double fy(double y) const { return (y - canvas_box().y) * fb::H / canvas_box().h; }

    uint8_t paint_value() const { return tool_ == Tool::Eraser ? 0 : uint8_t(ink_); }

    // The frame pixels a nib touched between two points: the desk repaints only those.
    void mark(double x0, double y0, double x1, double y1) {
        const int r = nib() / 2 + 2;
        dirty_x0_ = std::min(dirty_x0_, int(std::floor(std::min(x0, x1))) - r);
        dirty_y0_ = std::min(dirty_y0_, int(std::floor(std::min(y0, y1))) - r);
        dirty_x1_ = std::max(dirty_x1_, int(std::ceil(std::max(x0, x1))) + r);
        dirty_y1_ = std::max(dirty_y1_, int(std::ceil(std::max(y0, y1))) + r);
    }

    void pour(double x, double y) {
        auto before = frame().px;
        if (fb::flood(frame().px, int(fx(x)), int(fy(y)), uint8_t(ink_)) > 0) {
            push_undo({Undo::Paint, frame().key, cur_, std::move(before)});
            touched(frame());
            changed();
            haptic(Haptic::Key);
        } else {
            haptic(Haptic::Edge);
        }
        refresh();
    }

    void begin_stroke(double x, double y) {
        push_undo({Undo::Paint, frame().key, cur_, frame().px});
        painting_ = true;
        last_fx_ = fx(x), last_fy_ = fy(y);
        fb::stamp(frame().px, last_fx_, last_fy_, nib(), paint_value());
        touched(frame());
        mark(last_fx_, last_fy_, last_fx_, last_fy_);
        redraw(Screen::Bottom);
    }

    void continue_stroke(double x, double y) {
        const double nx = fx(x), ny = fy(y);
        if (nx == last_fx_ && ny == last_fy_) {
            return;
        }
        fb::segment(frame().px, last_fx_, last_fy_, nx, ny, nib(), paint_value());
        touched(frame());
        mark(last_fx_, last_fy_, nx, ny);
        last_fx_ = nx, last_fy_ = ny;
        redraw(Screen::Bottom);
    }

    void end_stroke() {
        painting_ = false;
        // A stroke that changed nothing leaves no undo step and no change.
        if (!undo_.empty() && undo_.back().kind == Undo::Paint && undo_.back().px == frame().px) {
            undo_.pop_back();
            refresh(Screen::Bottom);
            return;
        }
        changed();
        refresh(); // the light box above shows the frame as it is now; the undo button wakes
    }

    // A second finger came down mid-stroke: that was the start of a swipe, not a line.
    void cancel_stroke() {
        if (!painting_) {
            return;
        }
        painting_ = false;
        if (!undo_.empty() && undo_.back().kind == Undo::Paint) {
            frame().px = std::move(undo_.back().px);
            undo_.pop_back();
            touched(frame());
        }
        refresh(Screen::Bottom);
    }

    // ---- playback ---------------------------------------------------------------------------------------------
    void play() {
        if (playing_) {
            return;
        }
        playing_ = true;
        play_i_ = cur_;
        play_due_ = now() + period();
        haptic(Haptic::Select);
        refresh();
    }

    void stop() {
        if (!playing_) {
            return;
        }
        playing_ = false;
        refresh();
    }

    void tick_playback() {
        if (!playing_) {
            return;
        }
        const uint32_t t = now();
        if (int32_t(t - play_due_) >= 0) {
            play_i_ = (play_i_ + 1) % std::max(1, count());
            play_ticks_++;
            play_due_ += period();
            if (int32_t(t - play_due_) >= 0) {
                play_due_ = t + period(); // late (a long step): no catching up
            }
            redraw(Screen::Top);
        }
        wake_in(std::max(1, int(int32_t(play_due_ - t))));
    }

    // The live loop's frames: up to four, ending at the current one (or starting at it, on the first).
    void preview_range(int& from, int& to) const {
        if (cur_ >= 1) {
            from = std::max(0, cur_ - 3), to = cur_;
        } else {
            from = 0, to = std::min(count() - 1, 3);
        }
    }

    int preview_frame() const {
        int from = 0, to = 0;
        preview_range(from, to);
        return from + preview_i_ % std::max(1, to - from + 1);
    }

    void tick_preview() {
        const bool want = !playing_ && count() > 1 && (mode_ == Mode::Draw || mode_ == Mode::Menu) &&
                          now() - last_input_ < preview_idle_ms && !stage_hidden_;
        if (want != previewing_) {
            previewing_ = want;
            preview_i_ = 0;
            preview_due_ = now() + period();
            redraw(Screen::Top);
        }
        if (!previewing_) {
            return;
        }
        const uint32_t t = now();
        if (int32_t(t - preview_due_) >= 0) {
            preview_i_++;
            preview_due_ += period();
            if (int32_t(t - preview_due_) >= 0) {
                preview_due_ = t + period();
            }
            redraw(Screen::Top);
        }
        const uint32_t idle_end = last_input_ + preview_idle_ms;
        wake_in(std::max(1, int(std::min(int32_t(preview_due_ - t), int32_t(idle_end - t)))));
    }

    void set_fps(int fps) {
        fps = std::clamp(fps, fb::min_fps, fb::max_fps);
        if (fps == book_.fps) {
            haptic(Haptic::Edge);
            return;
        }
        book_.fps = fps;
        changed();
        haptic(Haptic::Tick);
        refresh();
    }

    void speed(int step) {
        const int i = std::clamp(fps_index() + step, 0, int(std::size(fps_steps)) - 1);
        set_fps(fps_steps[i]);
    }

    void motion(double dt) {
        bool moving = false;
        // While the film runs the strip steps with it, frame by frame like a projector's gate.
        if (playing_) {
            strip_pos_ = play_i_;
        } else if (animations()) {
            moving |= kit::approach(strip_pos_, cur_, dt, .08, .002);
        } else {
            strip_pos_ = cur_;
        }
        if (!playing_ && std::abs(strip_pos_ - cur_) < .002) {
            strip_pos_ = cur_;
        }
        if (moving) {
            animate();
            redraw(Screen::Top);
        }
    }

    // ---- export -----------------------------------------------------------------------------------------------
    // A GIF and a picture of the frames into the Album's folder (the GIF's frames as the panels show them). It runs on a thread while a card shows how far it got; B stops it.
    void export_book() {
        if (job_) {
            return;
        }
        keep_book();
        if (playing_) {
            stop();
        }
        auto job = std::make_unique<ExportJob>();
        for (const auto& f : book_.frames) {
            job->frames.push_back(f.px);
        }
        job->fps = book_.fps;
        job->album = album_folder(data_dir());
        // The Album names pictures by when they were taken: <YYYYMMDD-HHMMSS>[-n].
        std::string stem = stamp_now();
        for (int n = 2; fb::fs::exists(job->album / (stem + ".png")) || fb::fs::exists(job->album / (stem + ".gif"));
             n++) {
            stem = stamp_now() + "-" + std::to_string(n);
        }
        job->stem = stem;
        job_ = std::move(job);
        export_shown_ = -1;
        mode_ = Mode::Export;
        ExportJob* raw = job_.get();
        worker_ = std::thread([raw] { raw->run(); });
        haptic(Haptic::Select);
        refresh();
    }

    void tick_export() {
        if (!job_) {
            return;
        }
        if (!job_->finished) {
            animate(); // the card's bar moves; this also keeps a scripted run going until the export is done
            if (job_->done != export_shown_) {
                export_shown_ = job_->done, redraw(Screen::Bottom);
            }
            return;
        }
        finish_export(false);
    }

    // Waits for the thread (stopping it first when `cancel`), then says how it went.
    void finish_export(bool cancel) {
        if (!job_) {
            return;
        }
        if (cancel) {
            job_->cancel = true;
        }
        if (worker_.joinable()) {
            worker_.join();
        }
        const bool ok = job_->ok, cancelled = job_->cancel;
        last_export_ = job_->stem;
        job_.reset();
        if (mode_ == Mode::Export) {
            mode_ = Mode::Draw;
        }
        if (cancel && !started_) {
            return; // closing: no one to tell
        }
        if (ok) {
            // The Album shows the picture; the film itself is in its folder, which Files calls Screenshots.
            toast(tr("Saved to the Album") + "  ·  GIF: " + tr("Files") + " > " + tr("Screenshots"), 1);
            haptic(Haptic::Save);
        } else if (cancelled) {
            toast(tr("Export stopped"), 0);
            haptic(Haptic::Back);
        } else {
            toast(tr("Export failed: is the card full?"), 3);
            haptic(Haptic::Error);
        }
        refresh();
    }

    void export_input(const kit::Input& in) {
        if (in.pressed(Button::B) || (in.touch.tap() && export_stop_box().contains(in.touch.x, in.touch.y))) {
            finish_export(true);
        }
    }

    static Box export_card() { return {96, 140, 448, 200}; }

    static Box export_stop_box() { return {232, 266, 176, 56}; }

    // ---- input: drawing ---------------------------------------------------------------------------------------
    int widget_at(int x, int y) const {
        for (int i = 0; i < tool_count; i++) {
            Box b = tool_box(i);
            b.y -= 2, b.h += 4;
            if (b.contains(x, y)) {
                return WTool0 + i;
            }
        }
        for (int i = 1; i <= fb::inks; i++) {
            Box b = swatch_box(i);
            b.x -= 1, b.w += 2, b.y -= 6, b.h += 12;
            if (b.contains(x, y)) {
                return WSwatch1 + i - 1;
            }
        }
        if (prev_button.contains(x, y)) {
            return WPrev;
        }
        if (next_button.contains(x, y)) {
            return WNext;
        }
        if (new_button.contains(x, y)) {
            return WNew;
        }
        return WNone;
    }

    void set_tool(Tool t) {
        tool_ = t;
        haptic(Haptic::Tick);
        save_soon();
        refresh(Screen::Bottom);
    }

    void activate(int w) {
        if (w >= WTool0 && w < WTool0 + tool_count) {
            switch (w - WTool0) {
            case 0:
                set_tool(Tool::Pen);
                break;
            case 1:
                set_tool(Tool::Eraser);
                break;
            case 2:
                set_tool(Tool::Fill);
                break;
            case 3:
                size_ = (size_ + 1) % 3;
                if (tool_ == Tool::Fill) {
                    tool_ = Tool::Pen;
                }
                haptic(Haptic::Tick);
                save_soon();
                refresh(Screen::Bottom);
                break;
            case 4:
                do_undo();
                break;
            case 5:
                playing_ ? stop() : play();
                break;
            case 6:
                open_menu(false);
                break;
            }
        } else if (w >= WSwatch1 && w < WSwatch1 + fb::inks) {
            ink_ = w - WSwatch1 + 1;
            if (tool_ == Tool::Eraser) {
                tool_ = Tool::Pen;
            }
            haptic(Haptic::Tick);
            save_soon();
            refresh(Screen::Bottom);
        } else if (w == WPrev) {
            go(cur_ - 1);
        } else if (w == WNext) {
            go(cur_ + 1);
        } else if (w == WNew) {
            add_frame(copies_);
        }
    }

    // The stroke finger's samples this step, every one of them (a fast curve stays a curve, not a few straight
    // pieces), else where the finger is now.
    void follow_stroke(const kit::Input& in) {
        bool any = false;
        for (const auto& p : in.touches) {
            if (p.finger == stroke_finger_ && p.phase != 0) {
                continue_stroke(p.x, p.y), any = true;
            }
        }
        if (!any && (in.touch.down || in.touch.ended)) {
            continue_stroke(in.touch.x, in.touch.y);
        }
    }

    void draw_input(const kit::Input& in) {
        const auto& t = in.touch;
        // Two fingers on the canvas: a swipe steps between frames (left for the next), the strip above follows.
        if (in.fingers.size() >= 2) {
            double cx = 0;
            for (const auto& f : in.fingers) {
                cx += f.x;
            }
            cx /= double(in.fingers.size());
            if (!two_) {
                two_ = true;
                two_x_ = cx;
                filling_ = false;
                cancel_stroke();
                if (pressed_ != WNone) {
                    pressed_ = WNone, refresh(Screen::Bottom);
                }
            } else if (std::abs(cx - two_x_) > 56) {
                go(cur_ + (cx < two_x_ ? 1 : -1));
                two_x_ = cx;
            }
        }
        if (two_) {
            if (in.fingers.empty() && !t.down) {
                two_ = false;
            }
            return;
        }
        if (t.began) {
            pressed_ = WNone;
            if (in_canvas(t.start_x, t.start_y)) {
                stroke_finger_ = in.fingers.empty() ? -1 : in.fingers.front().finger;
                for (const auto& p : in.touches) {
                    if (p.phase == 0) {
                        stroke_finger_ = p.finger;
                        break;
                    }
                }
                if (tool_ == Tool::Fill) {
                    filling_ = true; // poured as the finger lifts: a second finger makes it a swipe
                } else {
                    begin_stroke(t.start_x, t.start_y);
                }
            } else {
                pressed_ = widget_at(t.start_x, t.start_y);
                if (pressed_ != WNone) {
                    haptic(Haptic::Tick);
                }
                refresh(Screen::Bottom);
            }
        }
        if (painting_) {
            follow_stroke(in);
        }
        if (t.ended) {
            if (filling_) {
                filling_ = false;
                if (in_canvas(t.x, t.y)) {
                    pour(t.x, t.y);
                }
            } else if (painting_) {
                end_stroke();
            } else if (pressed_ != WNone) {
                const int w = pressed_;
                pressed_ = WNone;
                if (widget_at(t.x, t.y) == w) {
                    activate(w);
                }
                refresh(Screen::Bottom);
            }
        }
        if (painting_ || filling_) {
            return; // buttons wait for the pen to lift
        }
        if (in.pressed(Button::A)) {
            add_frame(copies_);
        }
        if (in.pressed(Button::B)) {
            do_undo();
        }
        if (in.pressed(Button::X)) {
            playing_ ? stop() : play();
        }
        if (in.pressed(Button::Y)) {
            set_tool(tool_ == Tool::Pen ? Tool::Eraser : tool_ == Tool::Eraser ? Tool::Fill : Tool::Pen);
        }
        if (in.pressed(Button::L)) {
            go(cur_ - 1);
        }
        if (in.pressed(Button::R)) {
            go(cur_ + 1);
        }
        if (in.pressed(Button::Left) || in.pressed(Button::Right)) {
            ink_ = (ink_ - 1 + (in.pressed(Button::Right) ? 1 : fb::inks - 1)) % fb::inks + 1;
            if (tool_ == Tool::Eraser) {
                tool_ = Tool::Pen;
            }
            haptic(Haptic::Tick);
            save_soon();
            refresh(Screen::Bottom);
        }
        if (in.pressed(Button::Up)) {
            speed(1);
        }
        if (in.pressed(Button::Down)) {
            speed(-1);
        }
        if (in.pressed(Button::Start)) {
            open_menu(true);
        }
        if (in.pressed(Button::Select)) {
            open_library();
        }
    }

    // ---- input: the frame menu --------------------------------------------------------------------------------
    std::string menu_label(int i) const {
        switch (i) {
        case 0:
            return "New blank frame";
        case 1:
            return "Duplicate frame";
        case 2:
            return "Insert before";
        case 3:
            return "Delete frame";
        case 4:
            return "Clear frame";
        case 5:
            return onion_ == 0 ? "Ghosts: off" : onion_ == 1 ? "Ghosts: before" : "Ghosts: both";
        case 6:
            return "Slower";
        case 7:
            return "Faster";
        case 8:
            return copies_ ? "A copies frame" : "A adds blank";
        case 9:
            return "Export GIF";
        case 10:
            return "Flipbooks";
        default:
            return "Close";
        }
    }

    bool menu_enabled(int i) const { return i != 3 || count() > 1; }

    void open_menu(bool focus) {
        if (playing_) {
            stop();
        }
        mode_ = Mode::Menu;
        menu_focus_shown_ = focus;
        haptic(Haptic::Select);
        refresh();
    }

    void close_menu() {
        mode_ = Mode::Draw;
        haptic(Haptic::Back);
        refresh();
    }

    void menu_do(int i) {
        if (!menu_enabled(i)) {
            haptic(Haptic::Edge);
            toast(tr("The only frame stays: clear it instead"), 0);
            return;
        }
        haptic(Haptic::Key);
        switch (i) {
        case 0:
            close_menu();
            add_frame(false);
            break;
        case 1:
            close_menu();
            add_frame(true);
            break;
        case 2:
            close_menu();
            insert_before();
            break;
        case 3:
            close_menu();
            delete_frame();
            break;
        case 4:
            close_menu();
            clear_frame();
            break;
        case 5:
            onion_ = (onion_ + 1) % 3;
            save_soon();
            refresh();
            break;
        case 6:
            speed(-1);
            break;
        case 7:
            speed(1);
            break;
        case 8:
            copies_ = !copies_;
            save_soon();
            refresh();
            break;
        case 9:
            export_book();
            break;
        case 10:
            open_library();
            break;
        default:
            close_menu();
            break;
        }
    }

    void menu_input(const kit::Input& in) {
        auto move = [&](int d) {
            menu_focus_ = (menu_focus_ + d + menu_items) % menu_items;
            menu_focus_shown_ = true;
            haptic(Haptic::Tick);
            refresh(Screen::Bottom);
        };
        if (in.pressed(Button::Left)) {
            move(-1);
        }
        if (in.pressed(Button::Right)) {
            move(1);
        }
        if (in.pressed(Button::Up)) {
            move(-menu_cols);
        }
        if (in.pressed(Button::Down)) {
            move(menu_cols);
        }
        if (in.pressed(Button::A)) {
            menu_do(menu_focus_);
        } else if (in.pressed(Button::B) || in.pressed(Button::Start)) {
            close_menu();
        } else if (in.pressed(Button::Select)) {
            open_library();
        }
        const auto& t = in.touch;
        if (mode_ != Mode::Menu) {
            return;
        }
        if (t.began) {
            pressed_ = WNone;
            for (int i = 0; i < menu_items; i++) {
                if (menu_item_box(i).contains(t.start_x, t.start_y)) {
                    pressed_ = 100 + i;
                }
            }
            menu_focus_shown_ = false;
            refresh(Screen::Bottom);
        }
        if (t.ended && pressed_ >= 100) {
            const int i = pressed_ - 100;
            pressed_ = WNone;
            if (menu_item_box(i).contains(t.x, t.y)) {
                menu_focus_ = i;
                menu_do(i);
            }
            refresh(Screen::Bottom);
        }
    }

    // ---- input: the library -----------------------------------------------------------------------------------
    void open_library() {
        if (playing_) {
            stop();
        }
        refresh_books();
        lib_sel_ = 0;
        for (int i = 0; i < int(books_.size()); i++) {
            if (books_[size_t(i)].id == book_.id) {
                lib_sel_ = i;
            }
        }
        lib_list_.stop();
        lib_list_.scroll = std::clamp(lib_sel_ * lib_row_h - lib_view / 2 + lib_row_h / 2, 0, lib_list_.max);
        mode_ = Mode::Library;
        haptic(Haptic::Select);
        refresh();
    }

    void close_library() {
        mode_ = Mode::Draw;
        haptic(Haptic::Back);
        refresh();
    }

    const fb::Book* selected_book() const {
        return lib_sel_ >= 0 && lib_sel_ < int(books_.size()) ? &books_[size_t(lib_sel_)] : nullptr;
    }

    void new_book() {
        if (!keep_book()) {
            return;
        }
        create_book(lib_.list());
        stop();
        mode_ = Mode::Draw;
        toast(fill(tr("New flipbook: {0}"), {book_.name}), 1);
        haptic(Haptic::Select);
        save_soon();
        refresh();
    }

    void open_selected() {
        const fb::Book* b = selected_book();
        if (!b) {
            return;
        }
        const std::string id = b->id;
        const Box from = thumb_in_row(lib_row(lib_sel_, lib_list_.offset()));
        open_book(id);
        if (book_.id != id) {
            return refresh(); // it said why; the library stays
        }
        mode_ = Mode::Draw;
        haptic(Haptic::Select);
        // The book's first page rises onto the stage.
        if (animations()) {
            auto picture = std::make_shared<std::vector<uint8_t>>(book_.frames.front().px);
            kit::Flight fl;
            fl.from_screen = Screen::Bottom;
            fl.from = from;
            fl.to_screen = Screen::Top;
            fl.to = stage_box();
            fl.seconds = .45;
            fl.arc = 24;
            stage_hidden_ = true;
            fl.draw = [picture](Canvas& c, const Box& at, double) {
                paint_frame(c, at, *picture);
            };
            fl.landed = [this] {
                stage_hidden_ = false;
                redraw(Screen::Top);
            };
            fly(fl);
        }
        refresh();
    }

    void start_rename() {
        const fb::Book* b = selected_book();
        if (!b) {
            return;
        }
        kb_book_ = b->id;
        kb_ = kit::Keyboard{};
        kb_.max_bytes = 40;
        kb_.set_text(b->name);
        text_input(true); // a Mac keyboard types straight in
        mode_ = Mode::Keyboard;
        haptic(Haptic::Select);
        refresh();
    }

    void ask_delete() {
        const fb::Book* b = selected_book();
        if (!b) {
            return;
        }
        confirm_id_ = b->id;
        confirm_name_ = b->name;
        mode_ = Mode::Confirm;
        haptic(Haptic::Select);
        refresh();
    }

    static Box thumb_in_row(const Box& row) { return {row.x + 10, row.y + 6, 85, 64}; }

    void select_book(int i, bool glide) {
        const int n = int(books_.size());
        i = std::clamp(i, 0, std::max(0, n - 1));
        if (i == lib_sel_) {
            return haptic(Haptic::Edge);
        }
        lib_sel_ = i;
        haptic(Haptic::Tick);
        if (glide) {
            // Keep the selection in view, a row from the edge when there is one.
            const int top = i * lib_row_h, view = lib_view - 8;
            int target = lib_list_.scroll;
            if (top - lib_row_h / 2 < target) {
                target = top - lib_row_h / 2;
            }
            if (top + lib_row_h + lib_row_h / 2 > target + view) {
                target = top + lib_row_h + lib_row_h / 2 - view;
            }
            lib_list_.to(target, now(), animations());
        }
        refresh();
    }

    void library_input(const kit::Input& in) {
        const int n = int(books_.size());
        if (in.pressed(Button::Up)) {
            select_book(lib_sel_ - 1, true);
        }
        if (in.pressed(Button::Down)) {
            select_book(lib_sel_ + 1, true);
        }
        if (in.pressed(Button::L)) {
            select_book(lib_sel_ - 4, true);
        }
        if (in.pressed(Button::R)) {
            select_book(lib_sel_ + 4, true);
        }
        if (in.pressed(Button::A)) {
            return open_selected();
        }
        if (in.pressed(Button::B)) {
            return close_library();
        }
        if (in.pressed(Button::X)) {
            return new_book();
        }
        if (in.pressed(Button::Y)) {
            return start_rename();
        }
        if (in.pressed(Button::Select)) {
            return ask_delete();
        }
        const auto& t = in.touch;
        // The list follows the finger (a flick coasts, the ends give); a tap picks a book, a tap on the picked one opens it, so
        // Rename and Delete reach every book by touch too.
        lib_list_.max = std::max(0, n * lib_row_h + 8 - lib_view);
        if (t.began) {
            pressed_ = WNone;
            lib_touching_ = t.start_y >= lib_top && t.start_y < lib_top + lib_view;
            for (int i = 0; i < 4; i++) {
                if (lib_action(i).contains(t.start_x, t.start_y)) {
                    pressed_ = 200 + i;
                }
            }
            if (lib_touching_) {
                for (int i = 0; i < n; i++) {
                    if (lib_row(i, lib_list_.offset()).contains(t.start_x, t.start_y)) {
                        pressed_ = 300 + i;
                    }
                }
            }
            refresh(Screen::Bottom);
        }
        if (lib_touching_ && lib_list_.touch(in, now())) {
            if (pressed_ >= 300) {
                pressed_ = WNone;
            }
            refresh(Screen::Bottom);
        }
        if (lib_list_.step(now())) {
            animate(), refresh(Screen::Bottom);
        }
        if (t.ended) {
            const int p = pressed_;
            pressed_ = WNone;
            lib_touching_ = false;
            if (p >= 300 && !t.moved) {
                if (p - 300 == lib_sel_) {
                    return open_selected();
                }
                return select_book(p - 300, true);
            }
            if (p >= 200 && p < 204 && lib_action(p - 200).contains(t.x, t.y)) {
                switch (p - 200) {
                case 0:
                    return new_book();
                case 1:
                    return start_rename();
                case 2:
                    return ask_delete();
                case 3:
                    return open_selected();
                }
            }
            refresh(Screen::Bottom);
        }
    }

    // ---- input: the keyboard ----------------------------------------------------------------------------------
    void kb_done(bool keep) {
        const std::string name = fb::clean_name(kb_.text);
        text_input(false);
        if (keep && !name.empty()) {
            rename_book(kb_book_, name);
        }
        mode_ = Mode::Library;
        refresh_books();
        haptic(keep ? Haptic::Select : Haptic::Back);
        refresh();
    }

    void rename_book(const std::string& id, const std::string& name) {
        if (id == book_.id) {
            book_.name = name;
            changed();
            keep_book();
            return;
        }
        fb::Book b;
        if (lib_.load(id, b)) {
            b.name = name;
            b.meta_dirty = true;
            b.modified = long(std::time(nullptr));
            if (!lib_.save(b)) {
                toast(tr("Could not save"), 3);
            }
        }
    }

    void keyboard_input(const kit::Input& in) {
        switch (kb_.update(in)) {
        case kit::Keyboard::Done:
            return kb_done(true);
        case kit::Keyboard::Cancelled:
            return kb_done(false);
        case kit::Keyboard::Typed:
            haptic(Haptic::Key);
            refresh();
            break;
        case kit::Keyboard::Moved:
            refresh();
            break;
        default:
            break;
        }
    }

    // ---- input: delete a book ---------------------------------------------------------------------------------
    Box confirm_button(int i) const { return {i ? 332 : 92, 300, 216, 64}; } // 0 Keep, 1 Delete

    void confirm_input(const kit::Input& in) {
        int choice = -1;
        if (in.pressed(Button::A)) {
            choice = 1;
        }
        if (in.pressed(Button::B)) {
            choice = 0;
        }
        const auto& t = in.touch;
        if (t.ended && !t.moved) {
            for (int i = 0; i < 2; i++) {
                if (confirm_button(i).contains(t.x, t.y)) {
                    choice = i;
                }
            }
        }
        if (choice == 1) {
            delete_book(confirm_id_);
        }
        if (choice >= 0) {
            mode_ = Mode::Library;
            refresh_books();
            haptic(choice ? Haptic::Back : Haptic::Select);
            refresh();
        }
    }

    void delete_book(const std::string& id) {
        if (id == book_.id) {
            // The open book goes: open the next newest, or start a fresh one.
            lib_.remove(id);
            auto rest = lib_.list();
            if (rest.empty() || !lib_.load(rest.front().id, book_)) {
                create_book(rest);
            }
            cur_ = 0;
            strip_pos_ = 0;
            undo_.clear();
            thumbs_.clear();
            save_soon();
        } else {
            lib_.remove(id);
        }
        toast(tr("Flipbook deleted"), 0);
    }

    // ---- scripted commands (tests) ----------------------------------------------------------------------------
    void run_script(const std::string& all) {
        std::istringstream cmds(all);
        for (std::string cmd; std::getline(cmds, cmd, ';');) {
            std::istringstream words(cmd);
            std::string op;
            words >> op;
            auto point = [](const std::string& w, int& x, int& y) {
                return std::sscanf(w.c_str(), "%d,%d", &x, &y) == 2;
            };
            if (op == "stroke") {
                std::string w;
                int x = 0, y = 0;
                bool first = true;
                while (words >> w) {
                    if (point(w, x, y)) {
                        if (first && tool_ == Tool::Fill) {
                            pour(x, y);
                            break;
                        }
                        if (first) {
                            begin_stroke(x, y), first = false;
                        } else {
                            continue_stroke(x, y);
                        }
                    }
                }
                if (!first && painting_) {
                    end_stroke();
                }
            } else if (op == "fill") {
                std::string w;
                int x = 0, y = 0;
                if (words >> w && point(w, x, y)) {
                    pour(x, y);
                }
            } else if (op == "tool") {
                std::string w;
                words >> w;
                tool_ = w == "eraser" ? Tool::Eraser : w == "fill" ? Tool::Fill : Tool::Pen;
            } else if (op == "ink") {
                int v = 1;
                words >> v;
                ink_ = std::clamp(v, 1, fb::inks);
            } else if (op == "size") {
                int v = 1;
                words >> v;
                size_ = std::clamp(v, 0, 2);
            } else if (op == "new") {
                add_frame(copies_);
            } else if (op == "blank") {
                add_frame(false);
            } else if (op == "dup") {
                add_frame(true);
            } else if (op == "insert") {
                insert_before();
            } else if (op == "delete") {
                delete_frame();
            } else if (op == "clear") {
                clear_frame();
            } else if (op == "undo") {
                do_undo();
            } else if (op == "next") {
                go(cur_ + 1);
            } else if (op == "prev") {
                go(cur_ - 1);
            } else if (op == "play") {
                play();
            } else if (op == "stop") {
                stop();
            } else if (op == "fps") {
                int v = 8;
                words >> v;
                set_fps(v);
            } else if (op == "onion") {
                int v = 1;
                words >> v;
                onion_ = std::clamp(v, 0, 2);
            } else if (op == "copies") {
                int v = 0;
                words >> v;
                copies_ = v != 0;
            } else if (op == "export") {
                export_book();
            } else if (op == "book-new") {
                new_book();
            } else if (op == "rename") {
                std::string rest;
                std::getline(words, rest);
                rename_book(book_.id, fb::clean_name(rest));
            } else if (op == "open") {
                std::string id;
                words >> id;
                open_book(id);
            } else if (op == "library") {
                open_library();
            } else if (op == "menu") {
                open_menu(true);
            } else if (op == "keyboard") {
                open_library();
                start_rename();
            } else if (op == "type") {
                std::string rest;
                std::getline(words, rest);
                if (mode_ == Mode::Keyboard) {
                    kb_.insert(rest.size() > 1 ? rest.substr(1) : "");
                }
            } else if (op == "confirm") {
                open_library();
                ask_delete();
            }
        }
        refresh();
    }

    // ---- drawing helpers --------------------------------------------------------------------------------------
    void button(Canvas& c, const Box& b, Rgb fill, bool pressed, bool focus = false) const {
        const auto& l = look();
        if (focus) {
            c.rounded_rect(b.x - 4, b.y - 4, b.w + 8, b.h + 8, 18, l.accent);
            c.rounded_rect(b.x - 2, b.y - 2, b.w + 4, b.h + 4, 16, l.background);
        }
        play::raised(c, l, b.x, b.y, b.w, b.h, 14, fill, pressed ? 1 : 0);
        play::touch_target(b);
    }

    // A key badge that reads on any fill: on an accent button it gets a light ring, so it does not melt in.
    void badge(Canvas& c, int x, int cy, const std::string& key, bool on_accent) const {
        if (on_accent) {
            play::disc(c, x + 12, cy, 14, look().on_accent);
        }
        kit::key_badge(c, look(), font(), x, cy, key);
    }

    void text_button(Canvas& c, const Box& b, const std::string& label, bool accent, bool pressed, bool focus = false,
                     std::string key = "", bool enabled = true) const {
        const auto& l = look();
        Rgb fill = accent ? l.accent : l.panel;
        if (!enabled) {
            fill = play::mix(fill, l.background, 140);
        }
        button(c, b, fill, pressed, focus);
        const Rgb ink = !enabled ? l.muted : accent ? l.on_accent : l.ink;
        const int dy = pressed ? 2 : 0;
        const std::string s = tr(label);
        int size = 20;
        if (!key.empty() && font().measure(s, 16) > b.w - 54) {
            key.clear(); // a long word (Umbenennen) needs the badge's room; the hints above name the key
        }
        if (font().measure(s, size) > b.w - 20 - (key.empty() ? 0 : 34)) {
            size = 16;
        }
        const std::string fit = font().fit(s, size, b.w - 20 - (key.empty() ? 0 : 34));
        if (key.empty()) {
            kit::text(c, font(), b.x + b.w / 2, font().centred(size, b.y + b.h / 2 + dy), fit, size, ink, 0);
        } else {
            const int w = font().measure(fit, size) + 34;
            const int x = b.x + (b.w - w) / 2;
            badge(c, x, b.y + b.h / 2 + dy, key, accent);
            kit::text(c, font(), x + 34, font().centred(size, b.y + b.h / 2 + dy), fit, size, ink);
        }
    }

    // A frame's thumbnail at `b` (thumb size), from the cache while the frame is unchanged.
    void thumb(Canvas& c, const Box& b, const fb::Frame& f) const {
        if (thumbs_scale_ != c.scale()) {
            thumbs_.clear(), thumbs_scale_ = c.scale();
        }
        auto it = thumbs_.find(f.key);
        if (it == thumbs_.end() || it->second.rev != f.rev || it->second.pic.w() != b.w || it->second.pic.h() != b.h) {
            Thumb t;
            t.rev = f.rev;
            t.pic.resize_like(c, b.w, b.h);
            paint_frame(t.pic, {0, 0, b.w, b.h}, f.px);
            if (thumbs_.size() > 600) {
                thumbs_.clear();
            }
            it = thumbs_.insert_or_assign(f.key, std::move(t)).first;
        }
        c.paste(it->second.pic, b.x, b.y);
    }

    void draw_strip(Canvas& c) const;
    void draw_rail(Canvas& c) const;
    void draw_library_top(Canvas& c) const;
    void draw_keyboard_top(Canvas& c) const;
    void build_desk(Canvas& c) const;
    void draw_desk(Canvas& c);
    void draw_menu(Canvas& c) const;
    void draw_library(Canvas& c) const;
    void draw_keyboard(Canvas& c) const;
    void draw_confirm(Canvas& c) const;
    void draw_export(Canvas& c) const;
    std::vector<kit::Hint> hints() const;
};

// ---- the top panel ------------------------------------------------------------------------------------------------

void Flipbook::draw_top(Canvas& c) {
    const auto& l = look();
    scale_ = c.scale();
    const Box stage = stage_box();
    if (mode_ == Mode::Library || mode_ == Mode::Confirm) {
        c.fill(l.background), draw_library_top(c);
    } else if (mode_ == Mode::Keyboard) {
        c.fill(l.background), draw_keyboard_top(c);
    } else {
        const DeskKey key{c.scale(), l.dark, l.accent.px()};
        if (key != top_key_ || top_base_.pixel_w() != c.pixel_w() || top_base_.pixel_h() != c.pixel_h()) {
            top_base_.resize_like(c, c.w(), c.h());
            top_base_.fill(l.background);
            play::soft_round(top_base_, stage.x - 2, stage.y + 4, stage.w + 4, stage.h + 4, 6, l.shadow(),
                             l.dark ? 110 : 40);
            top_key_ = key;
        }
        c.paste(top_base_, 0, 0);
        if (stage_hidden_) {
            c.fill_rect(stage.x, stage.y, stage.w, stage.h, l.panel);
        } else if (playing_) {
            paper(c, l, stage, book_.frames[size_t(std::min(play_i_, count() - 1))].px, {}, -1);
        } else if (previewing_) {
            // While you draw: the last few frames up to this one, looping at the film's speed, live.
            paper(c, l, stage, book_.frames[size_t(std::clamp(preview_frame(), 0, count() - 1))].px, {}, -1);
        } else {
            Ghosts g;
            if (cur_ > 0 && onion_ >= 1) {
                g.before = &book_.frames[size_t(cur_ - 1)].px;
            }
            if (cur_ + 1 < count() && onion_ == 2) {
                g.after = &book_.frames[size_t(cur_ + 1)].px;
            }
            paper(c, l, stage, frame().px, g, -1);
        }
        if ((playing_ || previewing_) && !stage_hidden_) {
            // A small tag in the stage's corner: which frame runs (a red light while the film plays), or the loop.
            std::string tag;
            if (playing_) {
                tag = std::to_string(play_i_ + 1) + " / " + std::to_string(count());
            } else {
                int from = 0, to = 0;
                preview_range(from, to);
                tag = fill(tr("Loop {0}–{1}"), {std::to_string(from + 1), std::to_string(to + 1)});
            }
            const int w = font().measure(tag, 16) + 40;
            c.rounded_rect(stage.x + 10, stage.y + 10, w, 28, 14, Rgb{20, 22, 28}, 150);
            play::disc(c, stage.x + 26, stage.y + 24, 5, playing_ ? Rgb{240, 80, 80} : Rgb{120, 200, 140});
            kit::text(c, font(), stage.x + 38, font().centred(16, stage.y + 24), tag, 16, Rgb{250, 250, 250});
        }
        draw_rail(c);
        draw_strip(c);
    }
    kit::key_hints(c, l, font(), 320, top_hints_cy, hints(), 0, 16);
}

std::vector<kit::Hint> Flipbook::hints() const {
    switch (mode_) {
    case Mode::Draw:
        return {{"A", tr(copies_ ? "Copy frame" : "New frame")},
                {"B", tr("Undo")},
                {"X", tr(playing_ ? "Stop" : "Play")},
                {"L R", tr("Frames")},
                {"START", tr("Menu")}};
    case Mode::Menu:
        return {{"A", tr("Choose")}, {"B", tr("Back")}, {"SELECT", tr("Flipbooks")}};
    case Mode::Library:
        return {{"A", tr("Open")}, {"X", tr("New")}, {"Y", tr("Rename")}, {"SELECT", tr("Delete")}, {"B", tr("Back")}};
    case Mode::Keyboard:
        return {
            {"X", tr("Delete")}, {"Y", tr("Shift")}, {"L R", tr("Move")}, {"START", tr("Done")}, {"B", tr("Cancel")}};
    case Mode::Confirm:
        return {{"A", tr("Delete")}, {"B", tr("Keep")}};
    case Mode::Export:
        return {{"B", tr("Stop")}};
    }
    return {};
}

void Flipbook::draw_rail(Canvas& c) const {
    const auto& l = look();
    const int cx = rail_x + rail_w / 2;
    kit::text(c, font(), cx, 30, font().fit(book_.name, 16, rail_w + 8), 16, l.muted, 0);
    c.fill_rect(rail_x + 10, 44, rail_w - 20, 1, l.line);
    kit::text(c, font(), cx, 76, tr("Frame"), 16, l.muted, 0);
    kit::text(c, font(), cx, 118, std::to_string((playing_ ? play_i_ : cur_) + 1), 36, l.ink, 0);
    kit::text(c, font(), cx, 146, fill(tr("of {0}"), {std::to_string(count())}), 20, l.muted, 0);
    c.fill_rect(rail_x + 10, 166, rail_w - 20, 1, l.line);
    kit::text(c, font(), cx, 196, tr("Speed"), 16, l.muted, 0);
    kit::text(c, font(), cx, 232, std::to_string(book_.fps), 36, l.ink, 0);
    kit::text(c, font(), cx, 258, tr("fps"), 20, l.muted, 0);
    c.fill_rect(rail_x + 10, 278, rail_w - 20, 1, l.line);
    // Playing or not: a disc with the glyph.
    const Rgb fill = playing_ ? l.accent : l.panel;
    play::raised(c, l, cx - 28, 294, 56, 56, 28, fill, 0);
    draw_glyph(c, playing_ ? Glyph::Stop : Glyph::Play, cx, 322, 24, playing_ ? l.on_accent : l.ink);
    kit::text(c, font(), cx, 380, tr(playing_ ? "Playing" : "Paused"), 16, l.muted, 0);
}

void Flipbook::draw_strip(Canvas& c) const {
    const auto& l = look();
    // The film: a dark band with sprocket holes, frames on it.
    const int band_y = strip_y - 6, band_h = thumb_h + 12;
    const Rgb film = l.dark ? Rgb{6, 8, 12} : Rgb{44, 46, 54};
    c.fill_rect(0, band_y, 640, band_h, film);
    const double shift = std::fmod(strip_pos_ * strip_pitch, 24.0);
    for (int x = -24; x < 664; x += 24) {
        const int hx = int(std::lround(x - shift));
        c.rounded_rect(hx, band_y + 1, 10, 3, 1, Rgb{150, 150, 160}, 120);
        c.rounded_rect(hx, band_y + band_h - 4, 10, 3, 1, Rgb{150, 150, 160}, 120);
    }
    const int lit = playing_ ? play_i_ : previewing_ ? preview_frame() : cur_;
    int from = 0, to = -1;
    if (previewing_) {
        preview_range(from, to);
    }
    const int first = std::max(0, int(std::floor(strip_pos_)) - 6), last = std::min(count() - 1, first + 13);
    for (int i = first; i <= last; i++) {
        const double off = i - strip_pos_;
        const int x = strip_centre + int(std::lround(off * strip_pitch));
        if (x + thumb_w < 0 || x > 640) {
            continue;
        }
        const Box b{x, strip_y, thumb_w, thumb_h};
        const auto& f = book_.frames[size_t(i)];
        if (std::find(hidden_keys_.begin(), hidden_keys_.end(), f.key) != hidden_keys_.end()) {
            c.rounded_rect(b.x, b.y, b.w, b.h, 4, l.accent, 60);
            continue;
        }
        if (i == lit) {
            c.rounded_rect(b.x - 4, b.y - 4, b.w + 8, b.h + 8, 6, l.accent);
        } else if ((playing_ || previewing_) && i == cur_) {
            c.rounded_rect(b.x - 3, b.y - 3, b.w + 6, b.h + 6, 5, l.muted);
        }
        thumb(c, b, f);
        if (i != lit && !(i >= from && i <= to)) {
            c.fill_rect(b.x, b.y, b.w, b.h, film, 45);
        }
    }
    // The ends fade into the film.
    for (int k = 0; k < 24; k++) {
        c.fill_rect(k, band_y, 1, band_h, film, 255 - k * 10);
        c.fill_rect(639 - k, band_y, 1, band_h, film, 255 - k * 10);
    }
}

void Flipbook::draw_library_top(Canvas& c) const {
    const auto& l = look();
    const fb::Book* b = selected_book();
    if (!b) {
        kit::text(c, font(), 320, 240, tr("No flipbooks yet"), 24, l.muted, 0);
        return;
    }
    static const std::vector<uint8_t> empty(fb::N, 0);
    const auto& px = b->id == book_.id ? book_.frames.front().px : b->frames.empty() ? empty : b->frames.front().px;
    paper(c, l, stage_box(), px);
    const int cx = rail_x + rail_w / 2;
    kit::text(c, font(), cx, 76, tr("Frames"), 16, l.muted, 0);
    kit::text(c, font(), cx, 118, std::to_string(b->id == book_.id ? count() : b->listed_frames), 36, l.ink, 0);
    c.fill_rect(rail_x + 10, 140, rail_w - 20, 1, l.line);
    kit::text(c, font(), cx, 172, tr("Speed"), 16, l.muted, 0);
    kit::text(c, font(), cx, 208, std::to_string(b->id == book_.id ? book_.fps : b->fps), 36, l.ink, 0);
    kit::text(c, font(), cx, 234, tr("fps"), 20, l.muted, 0);
    // The name on a label across the foot of the stage.
    const Box label{stage_area.x, 404, 608, 48};
    play::raised(c, l, label.x, label.y, label.w, label.h, 14, l.panel, 0, true, false);
    const std::string date = date_of(b->modified);
    const int date_w = date.empty() ? 0 : font().measure(date, 16) + 24;
    kit::text(c, font(), label.x + 20, font().centred(24, label.y + 24), font().fit(b->name, 24, label.w - 40 - date_w),
              24, l.ink);
    if (!date.empty()) {
        kit::text(c, font(), label.x + label.w - 20, font().centred(16, label.y + 24), date, 16, l.muted, 1);
    }
}

void Flipbook::draw_keyboard_top(Canvas& c) const {
    const auto& l = look();
    // The book's first page, so it is clear which one is being named.
    for (const auto& b : books_) {
        if (b.id == kb_book_) {
            static const std::vector<uint8_t> empty(fb::N, 0);
            const auto& px = b.id == book_.id   ? book_.frames.front().px
                             : b.frames.empty() ? empty
                                                : b.frames.front().px;
            paper(c, l, {208, 40, 224, 168}, px);
        }
    }
    kit::text(c, font(), 320, 262, tr("Name this flipbook"), 20, l.muted, 0);
    const std::string shown = kb_.text.empty() ? " " : kb_.text;
    const int w = std::min(560, font().measure(shown, 36));
    const std::string fit = font().measure(shown, 36) > 560 ? font().fit(shown, 36, 560) : shown;
    kit::text(c, font(), 320 - w / 2, 330, fit, 36, l.ink);
    c.fill_rect(320 + w / 2 + 4, 330 - font().ascent(36) - 2, 3, font().ascent(36) + 8, l.accent);
    c.fill_rect(80, 356, 480, 2, l.line);
}

// ---- the bottom panel ---------------------------------------------------------------------------------------------

void Flipbook::draw_bottom(Canvas& c) {
    scale_ = c.scale();
    switch (mode_) {
    case Mode::Draw:
        draw_desk(c);
        break;
    case Mode::Menu:
        draw_desk(c);
        draw_menu(c);
        break;
    case Mode::Export:
        draw_desk(c);
        draw_export(c);
        break;
    case Mode::Library:
        play::backdrop(c, look());
        draw_library(c);
        break;
    case Mode::Keyboard:
        play::backdrop(c, look());
        draw_keyboard(c);
        break;
    case Mode::Confirm:
        play::backdrop(c, look());
        draw_library(c);
        draw_confirm(c);
        break;
    }
}

// The desk: drawn whole into desk_ when anything but the paper changed, else only the part of the paper a stroke
// touched; then copied to the panel (a copy is cheap; drawing the tools and the paper each step is not).
void Flipbook::draw_desk(Canvas& c) {
    const auto& l = look();
    const DeskKey key{c.scale(), l.dark, l.accent.px()};
    const Box cb = canvas_box();
    Ghosts g;
    if (cur_ > 0 && onion_ >= 1) {
        g.before = &book_.frames[size_t(cur_ - 1)].px;
    }
    if (cur_ + 1 < count() && onion_ == 2) {
        g.after = &book_.frames[size_t(cur_ + 1)].px;
    }
    if (desk_stale_ || key != desk_key_ || desk_.pixel_w() != c.pixel_w() || desk_.pixel_h() != c.pixel_h()) {
        desk_.resize_like(c, c.w(), c.h());
        build_desk(desk_);
        desk_key_ = key;
        desk_stale_ = false;
    } else if (dirty_x1_ >= dirty_x0_ && dirty_y1_ >= dirty_y0_) {
        // Frame pixels to panel pixels, inside the paper's rim.
        const int x0 = desk_.to_px(cb.x), y0 = desk_.to_px(cb.y);
        const int dw = desk_.to_px(cb.x + cb.w) - x0, dh = desk_.to_px(cb.y + cb.h) - y0;
        Clip clip;
        clip.x0 = std::max(x0 + 1, x0 + int(std::floor(double(dirty_x0_) * dw / fb::W)));
        clip.y0 = std::max(y0 + 1, y0 + int(std::floor(double(dirty_y0_) * dh / fb::H)));
        clip.x1 = std::min(x0 + dw - 1, x0 + int(std::ceil(double(dirty_x1_ + 1) * dw / fb::W)));
        clip.y1 = std::min(y0 + dh - 1, y0 + int(std::ceil(double(dirty_y1_ + 1) * dh / fb::H)));
        paint_frame(desk_, cb, frame().px, g, 255, clip);
    }
    dirty_x0_ = fb::W, dirty_y0_ = fb::H, dirty_x1_ = dirty_y1_ = -1;
    c.paste(desk_, 0, 0);
}

void Flipbook::build_desk(Canvas& c) const {
    const auto& l = look();
    play::backdrop(c, l);
    Ghosts g;
    if (cur_ > 0 && onion_ >= 1) {
        g.before = &book_.frames[size_t(cur_ - 1)].px;
    }
    if (cur_ + 1 < count() && onion_ == 2) {
        g.after = &book_.frames[size_t(cur_ + 1)].px;
    }
    const Box cb = canvas_box();
    paper(c, l, cb, frame().px, g);
    play::touch_target(cb);

    // Tools.
    for (int i = 0; i < tool_count; i++) {
        const Box b = tool_box(i);
        const bool on = (i == 0 && tool_ == Tool::Pen) || (i == 1 && tool_ == Tool::Eraser) ||
                        (i == 2 && tool_ == Tool::Fill) || (i == 5 && playing_);
        const Rgb fill = on ? l.accent : l.panel;
        const bool down = pressed_ == WTool0 + i;
        button(c, b, fill, down);
        const Rgb ink = on ? l.on_accent : l.ink;
        const int cx = b.x + b.w / 2, cy = b.y + b.h / 2 + (down ? 2 : 0);
        switch (i) {
        case 0:
            draw_glyph(c, Glyph::Pen, cx, cy, 24, on ? ink : rgb(fb::palette[ink_]));
            break;
        case 1:
            draw_glyph(c, Glyph::Eraser, cx, cy, 24, ink);
            break;
        case 2:
            draw_glyph(c, Glyph::Fill, cx, cy, 24, ink);
            break;
        case 3: {
            // The nib as it draws (its size in frame pixels beside it).
            const int n = nib();
            const int r = std::clamp(n, 2, 12);
            play::disc(c, cx - 14, cy, r, tool_ == Tool::Eraser ? l.muted : rgb(fb::palette[ink_]));
            kit::text(c, font(), cx + 16, font().centred(20, cy), std::to_string(n), 20, l.ink, 0);
            break;
        }
        case 4:
            draw_glyph(c, Glyph::Undo, cx, cy, 24, undo_.empty() ? play::mix(ink, fill, 150) : ink);
            break;
        case 5:
            draw_glyph(c, playing_ ? Glyph::Stop : Glyph::Play, cx, cy, 24, ink);
            break;
        case 6:
            draw_glyph(c, Glyph::Menu, cx, cy, 24, ink);
            break;
        }
    }
    // The palette.
    for (int i = 1; i <= fb::inks; i++) {
        const Box b = swatch_box(i);
        const bool on = i == ink_ && tool_ != Tool::Eraser;
        if (on) {
            c.rounded_rect(b.x - 4, b.y - 4, b.w + 8, b.h + 8, 16, l.accent);
            c.rounded_rect(b.x - 2, b.y - 2, b.w + 4, b.h + 4, 14, l.background);
        }
        play::raised(c, l, b.x, b.y, b.w, b.h, 12, rgb(fb::palette[i]), pressed_ == WSwatch1 + i - 1 ? 1 : 0);
        play::touch_target(b);
    }
    // The frame buttons: back, forward (dim at the ends), and New frame.
    for (int k = 0; k < 2; k++) {
        const Box b = k ? next_button : prev_button;
        const bool can = k ? cur_ + 1 < count() : cur_ > 0;
        const bool down = pressed_ == (k ? WNext : WPrev);
        button(c, b, l.panel, down);
        draw_glyph(c, Glyph::Back, b.x + b.w / 2, b.y + b.h / 2 + (down ? 2 : 0), 24,
                   can ? l.ink : play::mix(l.ink, l.panel, 170), 255, k == 1);
    }
    button(c, new_button, l.accent, pressed_ == WNew);
    const int dy = pressed_ == WNew ? 2 : 0;
    draw_glyph(c, Glyph::Plus, new_button.x + 26, new_button.y + new_button.h / 2 + dy, 24, l.on_accent);
    kit::text(c, font(), new_button.x + 44, font().centred(20, new_button.y + new_button.h / 2 + dy),
              font().fit(tr("Frame"), 20, new_button.w - 52), 20, l.on_accent);
}

void Flipbook::draw_menu(Canvas& c) const {
    const auto& l = look();
    c.fill_rect(0, 0, 640, 480, l.shadow(), l.dark ? 150 : 90);
    const Box card{16, 16, 608, 448};
    play::soft_round(c, card.x, card.y + 6, card.w, card.h, 18, l.shadow(), l.dark ? 120 : 50);
    c.rounded_rect(card.x, card.y, card.w, card.h, 18, l.background);
    c.rounded_rect(card.x + 1, card.y + 1, card.w - 2, card.h - 2, 17, l.panel, 120);
    const std::string head = fill(tr("Frame {0} of {1}"), {std::to_string(cur_ + 1), std::to_string(count())}) +
                             "  ·  " + std::to_string(book_.fps) + " " + tr("fps");
    kit::text(c, font(), 40, font().centred(24, 50), head, 24, l.ink);
    kit::text(c, font(), 600, font().centred(16, 50), font().fit(book_.name, 16, 220), 16, l.muted, 1);
    for (int i = 0; i < menu_items; i++) {
        const bool accent = i == 9;
        text_button(c, menu_item_box(i), menu_label(i), accent, pressed_ == 100 + i,
                    menu_focus_shown_ && menu_focus_ == i, "", menu_enabled(i));
    }
}

void Flipbook::draw_export(Canvas& c) const {
    const auto& l = look();
    c.fill_rect(0, 0, 640, 480, l.shadow(), l.dark ? 150 : 90);
    const Box card = export_card();
    play::soft_round(c, card.x, card.y + 6, card.w, card.h, 18, l.shadow(), l.dark ? 120 : 50);
    c.rounded_rect(card.x, card.y, card.w, card.h, 18, l.background);
    c.rounded_rect(card.x + 1, card.y + 1, card.w - 2, card.h - 2, 17, l.panel, 120);
    const int total = job_ ? int(job_->frames.size()) : 1, done = job_ ? job_->done.load() : total;
    kit::text(c, font(), 320, card.y + 46, tr("Saving to the Album"), 24, l.ink, 0);
    kit::text(c, font(), 320, card.y + 76, fill(tr("Frame {0} of {1}"), {std::to_string(done), std::to_string(total)}),
              16, l.muted, 0);
    const Box bar{card.x + 40, card.y + 92, card.w - 80, 14};
    play::sunken(c, l, bar, 7);
    const int w = int(std::lround(double(bar.w) * std::clamp(double(done) / std::max(1, total), 0.0, 1.0)));
    if (w > 0) {
        c.rounded_rect(bar.x, bar.y, std::max(14, w), bar.h, 7, l.accent);
    }
    const Box stop = export_stop_box();
    play::raised(c, l, stop.x, stop.y, stop.w, stop.h, 14, l.panel, 0);
    const int tw = font().measure(tr("Stop"), 20) + 34, x = stop.x + (stop.w - tw) / 2;
    kit::key_badge(c, l, font(), x, stop.y + stop.h / 2, "B");
    kit::text(c, font(), x + 34, font().centred(20, stop.y + stop.h / 2), tr("Stop"), 20, l.ink);
}

void Flipbook::draw_library(Canvas& c) const {
    const auto& l = look();
    kit::text(c, font(), 24, font().centred(24, 34), tr("Flipbooks"), 24, l.ink);
    kit::text(c, font(), 616, font().centred(16, 34), std::to_string(books_.size()), 16, l.muted, 1);
    // The list, cut off above the action bar.
    Canvas list;
    list.resize_like(c, 640, lib_view);
    std::copy_n(c.data() + size_t(c.to_px(lib_top)) * size_t(c.pixel_w()), size_t(list.pixel_w()) * list.pixel_h(),
                list.data());
    const double scroll = lib_list_.offset();
    for (int i = 0; i < int(books_.size()); i++) {
        Box row = lib_row(i, scroll);
        row.y -= lib_top;
        if (row.y + row.h < 0 || row.y > list.h()) {
            continue;
        }
        const auto& b = books_[size_t(i)];
        const bool sel = i == lib_sel_;
        if (sel) {
            list.rounded_rect(row.x - 3, row.y - 3, row.w + 6, row.h + 6, 17, l.accent);
            list.rounded_rect(row.x - 1, row.y - 1, row.w + 2, row.h + 2, 15, l.background);
        }
        play::raised(list, l, row.x, row.y, row.w, row.h, 14, sel ? l.focus : l.panel, pressed_ == 300 + i ? 1 : 0);
        const Box t = thumb_in_row(row);
        static const std::vector<uint8_t> empty(fb::N, 0);
        paper(list, l, t,
              b.id == book_.id   ? book_.frames.front().px
              : b.frames.empty() ? empty
                                 : b.frames.front().px,
              {}, 3);
        const int count_now = b.id == book_.id ? count() : b.listed_frames;
        kit::text(list, font(), t.x + t.w + 18, row.y + 34, font().fit(b.name, 24, 330), 24, l.ink);
        const std::string sub = fill(tr(count_now == 1 ? "{0} frame" : "{0} frames"), {std::to_string(count_now)}) +
                                "  ·  " + std::to_string(b.id == book_.id ? book_.fps : b.fps) + " " + tr("fps");
        kit::text(list, font(), t.x + t.w + 18, row.y + 60, sub, 16, l.muted);
        if (b.id == book_.id) {
            const std::string open_now = tr("Open now");
            play::chip(list, l, font(), row.x + row.w - 24 - font().measure(open_now, 16) - 24, row.y + row.h / 2,
                       open_now, true);
        }
    }
    // Soft edges where books scroll under, and a bar when the list is longer than the view.
    if (scroll > 1) {
        for (int k = 0; k < 10; k++) {
            list.fill_rect(0, k, 640, 1, l.background, 200 - k * 20);
        }
    }
    if (scroll < lib_list_.max - 1) {
        for (int k = 0; k < 10; k++) {
            list.fill_rect(0, lib_view - 1 - k, 640, 1, l.background, 200 - k * 20);
        }
    }
    if (lib_list_.max > 0) {
        const double total = lib_view + lib_list_.max;
        const int bh = std::max(28, int(lib_view * lib_view / total));
        const double at = std::clamp(scroll / lib_list_.max, 0.0, 1.0);
        list.rounded_rect(632, 4 + int((lib_view - 8 - bh) * at), 3, bh, 1, l.muted, 160);
    }
    c.paste(list, 0, lib_top);
    for (int i = 0; i < 4; i++) {
        static const char* labels[] = {"New", "Rename", "Delete", "Open"};
        static const char* keys[] = {"X", "Y", "SELECT", "A"};
        text_button(c, lib_action(i), labels[i], i == 3, pressed_ == 200 + i, false, i == 2 ? "" : keys[i]);
    }
}

void Flipbook::draw_keyboard(Canvas& c) const {
    const auto& l = look();
    kit::text(c, font(), 24, font().centred(20, 40), tr("Rename flipbook"), 20, l.muted);
    kb_.draw_field(c, l, font(), {24, 66, 592, 64}, tr("Name"));
    kb_.draw(c, l, font());
}

void Flipbook::draw_confirm(Canvas& c) const {
    const auto& l = look();
    c.fill_rect(0, 0, 640, 480, l.shadow(), l.dark ? 160 : 100);
    const Box card{64, 96, 512, 296};
    play::soft_round(c, card.x, card.y + 6, card.w, card.h, 18, l.shadow(), l.dark ? 120 : 50);
    c.rounded_rect(card.x, card.y, card.w, card.h, 18, l.background);
    c.rounded_rect(card.x + 1, card.y + 1, card.w - 2, card.h - 2, 17, l.panel, 120);
    kit::text(c, font(), 320, 156, font().fit(fill(tr("Delete {0}?"), {confirm_name_}), 28, card.w - 48), 28, l.ink, 0);
    kit::text(c, font(), 320, 200, tr("Its frames go for good."), 20, l.muted, 0);
    kit::text(c, font(), 320, 230, tr("Exported GIFs stay."), 20, l.muted, 0);
    text_button(c, confirm_button(0), "Keep", false, false, false, "B");
    const Box del = confirm_button(1);
    const Rgb red{214, 64, 69};
    play::raised(c, l, del.x, del.y, del.w, del.h, 14, red);
    play::touch_target(del);
    const int w = font().measure(tr("Delete"), 20) + 34, x = del.x + (del.w - w) / 2;
    badge(c, x, del.y + del.h / 2, "A", true);
    kit::text(c, font(), x + 34, font().centred(20, del.y + del.h / 2), tr("Delete"), 20, Rgb{255, 255, 255});
}

// ---- --dump -----------------------------------------------------------------------------------------------------

int dump() {
    const char* data = std::getenv("RGDS_APP_DATA");
    if (!data) {
        std::printf("RGDS_APP_DATA is not set\n");
        return 1;
    }
    fb::Library lib;
    lib.root = fb::fs::path(data) / "books";
    auto books = lib.list();
    std::sort(books.begin(), books.end(), [](const fb::Book& a, const fb::Book& b) { return a.id < b.id; });
    for (const auto& listed : books) {
        fb::Book b;
        if (!lib.load(listed.id, b)) {
            continue;
        }
        std::printf("book %s name=%s fps=%d frames=%zu\n", b.id.c_str(), b.name.c_str(), b.fps, b.frames.size());
        for (size_t i = 0; i < b.frames.size(); i++) {
            const auto& px = b.frames[i].px;
            const long inked = long(std::count_if(px.begin(), px.end(), [](uint8_t v) { return v != 0; }));
            std::printf("frame %zu key=%u ink=%ld sum=%08x\n", i, b.frames[i].key, inked, fb::checksum(px));
        }
    }
    kit::Store s;
    if (s.read((fb::fs::path(data) / "state.ini").string())) {
        std::printf("open=%s\n", s.get("book").c_str());
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    Flipbook app;
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        if (a == "--dump") {
            return dump();
        }
        if (a == "--script" && i + 1 < argc) {
            app.script = argv[++i];
        }
    }
    kit::Options options;
    options.title = "Flipbook";
    options.id = "flipbook";
    return kit::run(app, options, argc, argv);
}
