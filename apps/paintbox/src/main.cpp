// SPDX-License-Identifier: GPL-3.0-or-later
// Paintbox for RG DS Core: a paint program made for two screens, and for fun.
//
// The lower panel is the easel: the picture under your finger (whole, or zoomed in to paint the small bits), the
// tools down the right, the chosen tool's options and the paints along the foot. The upper panel is the gallery
// wall: the whole picture at its own 640x480, pixel for pixel, with a frame showing where the easel is zoomed in,
// and the sparkle, splash and confetti that go with painting. Magic effects, your drawings, the Album's photos and
// new paper all preview up there while you choose below.
//
// Tools: a brush in twelve paints, the rainbow and any colour picked from the picture; a spray can; a bucket that
// pours solid paint, a rainbow ringing out from your finger, stripes, dots or checks (and recolours the soft edge of
// a line too, so no white halo stays); lines, boxes, circles, hearts and stars; the Album's pixel stamps; the eraser;
// the colour picker; mirror drawing in two, four or eight ways. Undo and redo as far back as memory allows.
// Drawings are kept in the app's data and saved as you go; Save to Album puts a copy in the Album with confetti.
// The Album desk (src/launcher/photo_mode.hpp) lends its inks, rainbow, stamps, hearts, stars and lenses.
//
//   paintbox                     the app (rgds-appkit: --frames/--shot/--press/--tap as the kit documents)
//   paintbox --script "CMDS"     commands on the first step (tests), separated by ';': stroke x,y x,y...; fill x,y;
//                                stamp-at x,y; spray x,y N; shape x,y x,y; pick x,y; tool brush|spray|bucket|shapes|
//                                stamps|eraser|picker; ink N; size N; pattern N; shape-kind N; filled 0|1; stamp N;
//                                sym N; zoom N; undo; redo; effect N; flip; clear; new N; album; gallery; photos;
//                                open ID; menu; sounds 0|1
//   paintbox --dump              no window: the drawings in $RGDS_APP_DATA (ids, paper, checksums) and the state
// Positions in scripts are the lower panel's layout (as a finger would touch).
#include "gallery.hpp"
#include "picture.hpp"

#include "rgds/appkit.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <functional>
#include <map>
#include <random>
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

// ---- layout (640 x 480 units on each panel) -----------------------------------------------------------------------
// Bottom: the easel's view of the picture, the rail of tools to its right, the options strip and the paints below.
constexpr Box view_area{8, 8, 480, 360};
constexpr int rail_buttons = 12;

Box rail_box(int i) {
    return {496 + (i % 2) * 70, 8 + (i / 2) * 61, 66, 56};
}

constexpr int strip_y = 374, strip_h = 46, palette_y = 426, palette_h = 46;

Box swatch_box(int i) {
    return {8 + i * 45, palette_y, 43, palette_h};
}

Box stamp_box(int i) {
    return {8 + i * 52, palette_y, 50, palette_h};
}

constexpr double zooms[] = {.75, 1, 2, 4};
constexpr int zoom_count = 4;
constexpr double brush_sizes[] = {1.5, 3, 5.5, 10, 17}; // radius, picture pixels
constexpr double spray_sizes[] = {10, 20, 34};
constexpr double line_sizes[] = {1.5, 3.5, 7};

enum class Tool {
    Brush,
    Spray,
    Bucket,
    Shapes,
    Stamps,
    Eraser,
    Picker,
    Count
};
constexpr int tool_count = int(Tool::Count);
const char* const tool_names[tool_count] = {"Brush",  "Spray can", "Bucket",       "Shapes",
                                            "Stamps", "Eraser",    "Colour picker"};

// The rail after the seven tools.
enum Rail {
    RMirror = 7,
    RUndo = 8,
    RRedo = 9,
    RZoom = 10,
    RMenu = 11
};

enum class Mode {
    Draw,
    Menu,
    Effects,
    Gallery,
    Photos,
    NewSheet,
    Confirm
};

// Widgets under a finger.
enum Widget {
    WNone = -1,
    WRail0 = 0,
    WOpt0 = 20,
    WSwatch0 = 60,
    WMenu0 = 100,
    WAction0 = 200,
    WTile0 = 300,
    WBack = 900,
    WApply = 901
};

// A grid of picture tiles (gallery, photos, effects, paper): three across.
constexpr int grid_top = 56, grid_view = 348, tile_w = 192, tile_h = 144, tile_pitch_x = 204, tile_pitch_y = 156;

Box grid_tile(int i, double scroll) {
    return {14 + (i % 3) * tile_pitch_x, grid_top + 6 + (i / 3) * tile_pitch_y - int(std::lround(scroll)), tile_w,
            tile_h};
}

Box action_box(int i, int count) {
    const int w = (624 - (count - 1) * 8) / count;
    return {8 + i * (w + 8), 412, w, 56};
}

// The menu's buttons: three by three on a card.
constexpr int menu_items = 9;

// The effects' tiles: three by three, a picture and its name.
Box effect_tile(int i) {
    return {14 + (i % 3) * 206, 54 + (i / 3) * 140, 200, 134};
}

// New paper: three by two, a picture and its name.
Box paper_tile(int i) {
    return {14 + (i % 3) * 206, 58 + (i / 3) * 172, 200, 166};
}

constexpr Box back_button{8, 4, 132, 44};
constexpr Box apply_button{500, 4, 132, 44};

Rgb rgb(uint32_t v) {
    return pb::to_rgb(v);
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

// System > Date format (system.ini beside the owner's preferences): 0 DD/MM, 1 MM/DD, 2 DD.MM, 3 YYYY-MM-DD.
int date_format() {
    if (pb::userdata().empty()) {
        return 0;
    }
    const auto ini = pb::read_ini(pb::userdata() / "system.ini");
    const auto it = ini.find("date_format");
    return it == ini.end() ? 0 : std::clamp(std::atoi(it->second.c_str()), 0, 4);
}

// "05 Mar 2026, 14:05" (as the owner writes dates), in the owner's language.
std::string date_of(long when, bool twelve_hour) {
    if (when <= 0) {
        return "";
    }
    const std::time_t t = std::time_t(when);
    std::tm tm{};
    localtime_r(&t, &tm);
    static const int order = date_format();
    std::string s;
    if (order == 3) {
        char b[16];
        std::snprintf(b, sizeof b, "%04d-%02d-%02d", 1900 + tm.tm_year, tm.tm_mon + 1, tm.tm_mday);
        s = b;
    } else {
        static const char* months[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                         "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        char day[8];
        std::snprintf(day, sizeof day, "%02d", tm.tm_mday);
        s = kit::tr(order == 1 ? "{month} {day}, {year}" : "{day} {month} {year}");
        for (const auto& [key, value] : {std::pair<std::string, std::string>{"{day}", day},
                                         {"{month}", kit::tr(months[tm.tm_mon])},
                                         {"{year}", std::to_string(1900 + tm.tm_year)}}) {
            if (const size_t at = s.find(key); at != std::string::npos) {
                s.replace(at, key.size(), value);
            }
        }
    }
    char clock[16];
    if (twelve_hour) {
        std::snprintf(clock, sizeof clock, "%d:%02d %s", (tm.tm_hour + 11) % 12 + 1, tm.tm_min,
                      tm.tm_hour < 12 ? "AM" : "PM");
    } else {
        std::snprintf(clock, sizeof clock, "%02d:%02d", tm.tm_hour, tm.tm_min);
    }
    return s + "  " + clock;
}

// ---- glyphs: 12 x 12 in the system's pixel-icon manner, '#' the button's ink, 'c' the paint in hand, 'w' white ----
enum class Glyph {
    Brush,
    Spray,
    Bucket,
    Shapes,
    Stamp,
    Eraser,
    Picker,
    Mirror,
    Undo,
    Zoom,
    Menu,
    Back,
    Plus,
    Check
};

const char* glyph_art(Glyph g) {
    switch (g) {
    case Glyph::Brush:
        return "..........##"
               ".........###"
               "........###."
               ".......###.."
               "......###..."
               ".....###...."
               "....##......"
               "...#w#......"
               "..cccc......"
               ".ccccc......"
               ".cccc......."
               "cc..........";
    case Glyph::Spray:
        return "...##...c..c"
               "..####.c.c.."
               "..#ww#..c..c"
               ".######.c.c."
               ".#....#....."
               ".#cccc#....."
               ".#cccc#....."
               ".#cccc#....."
               ".#cccc#....."
               ".#....#....."
               ".######....."
               "............";
    case Glyph::Bucket:
        return "...##......."
               "..#..#......"
               "..#..#......"
               ".########..."
               "##########.."
               "##########.c"
               ".########.cc"
               "..######..cc"
               "...####...cc"
               "....##.....c"
               "..........cc"
               ".........ccc";
    case Glyph::Shapes:
        return ".....#......"
               "....#.#....."
               "...#...#...."
               "..#.....#..."
               ".#########.."
               "............"
               "..###.ccccc."
               ".#...#ccccc."
               ".#...#ccccc."
               ".#...#ccccc."
               "..###.ccccc."
               "............";
    case Glyph::Stamp:
        return "....####...."
               "...######..."
               "....####...."
               ".....##....."
               ".....##....."
               "..########.."
               ".##########."
               ".##########."
               "............"
               "..c..c..c..."
               ".cccccccccc."
               "..c..c..c...";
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
    case Glyph::Picker:
        return "........###."
               ".......#####"
               "........####"
               ".......###.."
               "......#.#..."
               ".....#.#...."
               "....#c#....."
               "...#c#......"
               "..#c#......."
               ".##........."
               "............"
               "c...........";
    case Glyph::Mirror:
        return ".....#......"
               ".##.....##.."
               "#cc#.#.#cc#."
               "#ccc#.#ccc#."
               ".#cc#.#cc#.."
               "..##.#.##..."
               ".#cc#.#cc#.."
               "#ccc#.#ccc#."
               "#cc#.#.#cc#."
               ".##.....##.."
               ".....#......"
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
    case Glyph::Zoom:
        return "..####......"
               ".#....#....."
               "#..##..#...."
               "#.####.#...."
               "#.####.#...."
               "#..##..#...."
               ".#....##...."
               "..#####.#..."
               ".......#.#.."
               "........#.#."
               ".........#.#"
               "..........#.";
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
    case Glyph::Check:
        return "............"
               "............"
               "..........##"
               ".........##."
               "........##.."
               ".......##..."
               "##....##...."
               ".##..##....."
               "..####......"
               "...##......."
               "............"
               "............";
    }
    return "";
}

void draw_glyph(Canvas& c, Glyph g, int cx, int cy, int size, Rgb ink, Rgb paint, int alpha = 255,
                bool mirror = false) {
    const char* art = glyph_art(g);
    // Whole panel pixels a cell, so the steps are even on the RG DS Plus's 1.6x panels too.
    const int cell = std::max(1, int(size * c.scale() / 12)), x0 = c.to_px(cx) - cell * 6, y0 = c.to_px(cy) - cell * 6;
    for (int j = 0; j < 12; j++) {
        for (int i = 0; i < 12; i++) {
            const char ch = art[j * 12 + (mirror ? 11 - i : i)];
            if (ch == '.') {
                continue;
            }
            const Rgb col = ch == 'c' ? paint : ch == 'w' ? Rgb{255, 255, 255} : ink;
            for (int y = 0; y < cell; y++) {
                for (int x = 0; x < cell; x++) {
                    c.put_px(x0 + i * cell + x, y0 + j * cell + y, col, alpha);
                }
            }
        }
    }
}

// ---- sounds: short and quiet, made here (as the Puzzle pack makes its own) ----------------------------------------
enum class Sfx {
    Pop,
    Splash,
    Tada,
    Undo,
    Pick,
    Magic,
    Paper,
    Count
};

struct Synth {
    std::vector<float> mix;

    explicit Synth(double seconds) : mix(size_t(seconds * double(kit::audio_rate)), 0.f) {}

    void bell(double at, double hz, double level, double length = .5) {
        const int rate = kit::audio_rate, start = int(at * rate), n = int(length * rate);
        for (int i = 0; i < n && start + i < int(mix.size()); i++) {
            const double t = double(i) / rate;
            const double v = std::sin(2 * M_PI * hz * t) * std::exp(-t * 6) +
                             .3 * std::sin(4 * M_PI * hz * t) * std::exp(-t * 11) +
                             .1 * std::sin(6 * M_PI * hz * t) * std::exp(-t * 18);
            mix[size_t(start) + size_t(i)] += float(v * level * std::min(1.0, t / .003));
        }
    }

    void noise(double at, double length, double level, double decay, double smooth, uint32_t seed) {
        std::mt19937 rng(seed);
        std::uniform_real_distribution<double> white(-1, 1);
        const int rate = kit::audio_rate, start = int(at * rate), n = int(length * rate);
        double lp = 0;
        for (int i = 0; i < n && start + i < int(mix.size()); i++) {
            const double t = double(i) / rate;
            lp += (white(rng) - lp) * smooth;
            mix[size_t(start) + size_t(i)] += float(lp * level * std::exp(-t * decay) * std::min(1.0, t / .004));
        }
    }

    void sweep(double at, double hz0, double hz1, double length, double level) {
        const int rate = kit::audio_rate, start = int(at * rate), n = int(length * rate);
        double phase = 0;
        for (int i = 0; i < n && start + i < int(mix.size()); i++) {
            const double t = double(i) / n;
            phase += 2 * M_PI * (hz0 * std::pow(hz1 / hz0, t)) / rate;
            const double env = std::min(1.0, t * 20) * (1 - t);
            mix[size_t(start) + size_t(i)] += float(std::sin(phase) * level * env);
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
    std::vector<kit::Sound> s(static_cast<size_t>(Sfx::Count));
    {
        Synth a(.2); // a stamp lands: boing
        a.sweep(0, 260, 820, .12, .32);
        a.bell(.06, 1320, .08, .14);
        s[size_t(Sfx::Pop)] = a.done();
    }
    {
        Synth a(.42); // paint poured: a bloop and a splash
        a.sweep(0, 620, 170, .2, .32);
        a.noise(.02, .34, .3, 11, .22, 7);
        s[size_t(Sfx::Splash)] = a.done();
    }
    {
        Synth a(1.3); // saved: ta-da
        const double notes[] = {523.3, 659.3, 784.0, 1046.5};
        for (int i = 0; i < 4; i++) {
            a.bell(i * .1, notes[i], .2, i == 3 ? 1 : .5);
        }
        a.bell(.3, 1318.5, .1, .9);
        s[size_t(Sfx::Tada)] = a.done();
    }
    {
        Synth a(.08);
        a.sweep(0, 880, 520, .07, .2);
        s[size_t(Sfx::Undo)] = a.done();
    }
    {
        Synth a(.07); // the dropper: plip
        a.sweep(0, 1500, 2300, .06, .22);
        s[size_t(Sfx::Pick)] = a.done();
    }
    {
        Synth a(.8); // magic: a twinkle up
        const double notes[] = {1568, 1976, 2349, 3136, 2637};
        for (int i = 0; i < 5; i++) {
            a.bell(i * .06, notes[i], .1, .5);
        }
        s[size_t(Sfx::Magic)] = a.done();
    }
    {
        Synth a(.36); // a fresh sheet: swish
        a.noise(0, .34, .34, 7, .06, 3);
        s[size_t(Sfx::Paper)] = a.done();
    }
    return s;
}

// ---- motion --------------------------------------------------------------------------------------------------------
// Glitter off the rainbow brush, drops from the bucket, sparkles from stamps and magic: in picture pixels, drawn
// over both panels' pictures (never into the picture).
struct Spark {
    double x = 0, y = 0, vx = 0, vy = 0, age = 0, life = .6, size = 2;
    uint32_t colour = 0xFFFFFFFFu;
    bool twinkle = false;
};

// Confetti for the Album, across both panels and the hinge (stage coordinates).
struct Confetto {
    double x = 0, y = 0, vx = 0, vy = 0, spin = 0, phase = 0, age = 0, life = 2.4;
    uint32_t colour = 0;
};

// =================================================================================================================

class Paintbox : public kit::App {
    Box menu_item_box(int i) const {
        const int col = i % 3, row = i / 3, w = 186, h = 96;
        const int y = 96 + row * (h + 14);
        return world_box({32 + col * (w + 9), y, w, h}, {32 + col * (w + 9), y + (col == 1 ? -6 : 4), w, h},
                         {30 + col * 195, y - 3, 190, h + 6});
    }

public:
    std::string script;

    ~Paintbox() override { finish_job(); }

    void load(const kit::Store& s) override {
        gal_.root = pb::fs::path(data_dir()) / "drawings";
        std::error_code ec;
        pb::fs::create_directories(gal_.root, ec);
        tool_ = Tool(std::clamp(int(s.integer("tool", 0)), 0, tool_count - 1));
        if (tool_ == Tool::Picker) {
            tool_ = Tool::Brush;
        }
        ink_ = std::clamp(int(s.integer("ink", 0)), 0, pb::slot_count - 1);
        picked_ = uint32_t(s.integer("picked", long(pb::rgba(128, 128, 128)))) | 0xFF000000u;
        brush_size_ = std::clamp(int(s.integer("brush_size", 2)), 0, 4);
        eraser_size_ = std::clamp(int(s.integer("eraser_size", 3)), 0, 4);
        spray_size_ = std::clamp(int(s.integer("spray_size", 1)), 0, 2);
        line_size_ = std::clamp(int(s.integer("line_size", 1)), 0, 2);
        pattern_ = pb::Pattern(std::clamp(int(s.integer("pattern", 0)), 0, int(pb::Pattern::Count) - 1));
        shape_ = pb::Shape(std::clamp(int(s.integer("shape", 2)), 0, int(pb::Shape::Count) - 1));
        filled_ = s.integer("filled", 0) != 0;
        stamp_ = std::clamp(int(s.integer("stamp", 0)), 0, int(photo::stamps.size()) - 1);
        stamp_size_ = std::clamp(int(s.integer("stamp_size", 1)), 0, 2);
        sym_ = pb::Sym(std::clamp(int(s.integer("sym", 0)), 0, int(pb::Sym::Count) - 1));
        sounds_on_ = s.integer("sounds", 1) != 0;
        const std::string id = s.get("drawing");
        if (id.empty() || !open_drawing(id, false)) {
            const auto list = gal_.list();
            if (list.empty() || !open_drawing(list.front().id, false)) {
                fresh(pb::Paper::White, 0, false);
            }
        }
        zoom_ = std::clamp(int(s.integer("zoom", 0)), 0, zoom_count - 1);
        pan_x_ = s.number("pan_x", 0), pan_y_ = s.number("pan_y", 0);
        clamp_pan();
    }

    void save(kit::Store& s) const override {
        // The picture is written here only at the end: until then tick_autosave does it on the worker. A changed colour
        // used to write it on this thread two seconds later, in the middle of the next stroke.
        if (closing()) {
            // The last pour lands before the picture is written (Home can come mid-splash).
            const_cast<Paintbox*>(this)->finish_fill();
            finish_job();
            if (autosave_result_.exchange(0) == 2) {
                dirty_ = true; // the last autosave did not reach the card
            }
            // A stroke still under the finger (Home or power off mid-line) is in pic_ already: it is kept as it is.
            if ((dirty_ || painting_) && gal_.save(id_, pic_, paper_, modified_, seed_, flipped_)) {
                dirty_ = false;
            }
        }
        s.set("drawing", id_);
        s.set("tool", int(tool_));
        s.set("ink", ink_);
        s.set("picked", long(picked_ & 0xFFFFFFu));
        s.set("brush_size", brush_size_);
        s.set("eraser_size", eraser_size_);
        s.set("spray_size", spray_size_);
        s.set("line_size", line_size_);
        s.set("pattern", int(pattern_));
        s.set("shape", int(shape_));
        s.set("filled", filled_);
        s.set("stamp", stamp_);
        s.set("stamp_size", stamp_size_);
        s.set("sym", int(sym_));
        s.set("sounds", sounds_on_);
        s.set("zoom", zoom_);
        s.set("pan_x", pan_x_);
        s.set("pan_y", pan_y_);
    }

    void update(const kit::Input& in, double dt) override {
        if (!started_) {
            started_ = true;
            show_hud();
        }
        if (!script.empty()) {
            run_script(script);
            script.clear();
        }
        if (in.buttons_used) {
            show_hud();
        }
        switch (mode_) {
        case Mode::Draw:
            draw_input(in, dt);
            break;
        case Mode::Menu:
            menu_input(in);
            break;
        case Mode::Effects:
            effects_input(in);
            break;
        case Mode::Gallery:
            gallery_input(in);
            break;
        case Mode::Photos:
            photos_input(in);
            break;
        case Mode::NewSheet:
            new_input(in);
            break;
        case Mode::Confirm:
            confirm_input(in);
            break;
        }
        tick_job();
        tick_fill(dt);
        tick_motion(dt);
        tick_lazy();
        tick_hud();
        tick_autosave();
    }

    void draw_top(Canvas& c) override;
    void draw_bottom(Canvas& c) override;
    void draw_stage(Canvas& c, Screen s, int top) override;

    // --dump and tests.
    const std::string& drawing_id() const { return id_; }

private:
    // ---- the drawing ------------------------------------------------------------------------------------------
    pb::Gallery gal_;
    pb::Pixels pic_, before_;
    pb::Pixels page_; // under the paint as it lies now (flipped with the picture); empty: plain paper
    uint32_t seed_ = 0;
    bool flipped_ = false;
    pb::Paper paper_ = pb::Paper::White;
    std::string id_;
    mutable bool dirty_ = false; // changes not yet written
    uint32_t dirty_at_ = 0;
    long modified_ = 0;
    // ---- tools ------------------------------------------------------------------------------------------------
    Tool tool_ = Tool::Brush, tool_before_pick_ = Tool::Brush;
    int ink_ = 0;
    uint32_t picked_ = 0xFF808080u;
    int brush_size_ = 2, eraser_size_ = 3, spray_size_ = 1, line_size_ = 1;
    pb::Pattern pattern_ = pb::Pattern::Solid;
    pb::Shape shape_ = pb::Shape::Ellipse;
    bool filled_ = false;
    int stamp_ = 0, stamp_size_ = 1;
    pb::Sym sym_ = pb::Sym::Off;
    int zoom_ = 0;
    double pan_x_ = 0, pan_y_ = 0;
    bool sounds_on_ = true;
    std::vector<kit::Sound> sounds_;
    Mode mode_ = Mode::Draw;
    bool started_ = false;
    double scale_ = 1; // the panels' layout scale (1.6 on the Plus), from the last canvas drawn
    std::mt19937 rng_{std::random_device{}()};

    // ---- undo: the part of the picture a change touched, as it was ---------------------------------------------
    struct Step {
        pb::Rect r;
        pb::Pixels px;
        bool flip = false; // the page was flipped too
    };

    std::vector<Step> undo_, redo_;
    static constexpr size_t undo_budget = 48u << 20, undo_steps = 60;

    // ---- a stroke under the finger ----------------------------------------------------------------------------
    pb::Painter painter_;
    bool painting_ = false;
    uint32_t stroke_at_ = 0; // when and where it began, and how far it has been (layout units)
    double stroke_x_ = 0, stroke_y_ = 0, stroke_far_ = 0;

    // Too young to be a line yet: a second finger now means a pinch. Later it is a thumb resting on the glass, which
    // used to take the whole line away.
    bool stroke_young() const { return now() - stroke_at_ < 250 && stroke_far_ < 24; }

    int64_t finger_ = 0;
    double last_x_ = 0, last_y_ = 0; // picture pixels
    double rainbow_t_ = 0, glitter_acc_ = 0;
    double anchor_x_ = 0, anchor_y_ = 0; // a shape's first corner
    bool ghost_ = false;                 // a stamp under the finger, not yet placed
    double spray_x_ = 0, spray_y_ = 0, spray_acc_ = 0;
    int pressed_ = WNone;
    // Two fingers on the easel: move and pinch.
    bool two_ = false;
    double two_cx_ = 0, two_cy_ = 0, two_dist_ = 0;
    // A pour spreading from the finger.
    pb::Fill fill_;
    size_t fill_done_ = 0;
    double fill_age_ = 0;
    bool filling_ = false;
    // Motion.
    std::vector<Spark> sparks_;
    std::vector<Confetto> confetti_;
    double pop_age_ = -1, pop_x_ = 0, pop_y_ = 0;
    int pop_stamp_ = 0, pop_scale_ = 5;
    uint32_t hud_until_ = 0;
    bool hud_shown_ = false;

    // ---- caches: the easel and the wall, drawn whole when anything but the picture changes ---------------------
    struct Key {
        float scale = 0;
        bool dark = false;
        uint32_t accent = 0;

        bool operator!=(const Key& o) const { return scale != o.scale || dark != o.dark || accent != o.accent; }
    };

    mutable Canvas desk_, wall_;
    bool desk_stale_ = true, wall_stale_ = true;
    pb::Rect desk_dirty_, wall_dirty_;
    Key desk_key_, wall_key_;

    // ---- menu, effects, gallery, photos, paper -----------------------------------------------------------------
    int menu_focus_ = 0;
    bool menu_focus_shown_ = false;
    int fx_sel_ = 0, fx_preview_of_ = -1;
    std::vector<pb::Pixels> fx_thumbs_;
    pb::Pixels fx_preview_;
    std::vector<pb::Drawing> drawings_;
    int gal_sel_ = 0;
    kit::Scroller gal_list_;
    std::map<std::string, pb::Pixels> gal_thumbs_;
    pb::Pixels gal_preview_;
    std::string gal_preview_id_;
    std::vector<pb::Photo> photos_;
    int ph_sel_ = 0, ph_preview_of_ = -1;
    bool ph_lower_ = false, ph_stacked_ = false;
    kit::Scroller ph_list_;
    std::map<std::string, pb::Pixels> ph_thumbs_;
    pb::Pixels ph_preview_;
    int new_sel_ = 0, new_preview_of_ = -1;
    uint32_t new_seed_ = 1;
    std::vector<pb::Pixels> new_thumbs_;
    pb::Pixels new_preview_;
    std::string confirm_id_;
    bool touch_list_ = false; // the finger is dragging a list (its lift is no tap)

    // ---- the writer: drawings and Album copies are encoded off the UI thread ----------------------------------
    mutable std::thread worker_;
    std::atomic<bool> working_{false};
    std::atomic<int> album_result_{0};            // 1 saved, 2 failed
    mutable std::atomic<int> autosave_result_{0}; // the same, for the drawing's own autosave

    void start_job(std::function<void()> job) {
        finish_job();
        working_ = true;
        worker_ = std::thread([this, job = std::move(job)] {
            job();
            working_ = false;
        });
    }

    void finish_job() const {
        if (worker_.joinable()) {
            worker_.join();
        }
    }

    void tick_job() {
        if (working_) {
            wake_in(60);
            return;
        }
        if (worker_.joinable()) {
            worker_.join();
        }
        if (const int r = autosave_result_.exchange(0)) {
            if (r == 2) {
                save_failed(); // dirty_ again: the next autosave (or Home) writes it
            } else {
                save_failed_ = false;
            }
        }
        if (const int r = album_result_.exchange(0)) {
            toast(tr(r == 1 ? "Saved to the Album" : "Could not save to the Album"), r == 1 ? 1 : 3);
            // The party waits for the picture to be there.
            if (r == 1) {
                haptic(Haptic::Save);
                sfx(Sfx::Tada);
                celebrate();
            } else {
                album_copy_.clear();
                haptic(Haptic::Error);
            }
        }
    }

    // ---- helpers ----------------------------------------------------------------------------------------------
    double zoom() const { return zooms[zoom_]; }

    uint32_t ink_colour() const {
        if (ink_ < pb::paint_count) {
            return pb::paints[size_t(ink_)];
        }
        if (ink_ == pb::rainbow_slot) {
            return pb::rainbow(rainbow_t_);
        }
        return picked_;
    }

    Rgb swatch_colour(int slot) const {
        return slot < pb::paint_count     ? rgb(pb::paints[size_t(slot)])
               : slot == pb::rainbow_slot ? rgb(pb::rainbow(rainbow_t_))
                                          : rgb(picked_);
    }

    double radius() const {
        switch (tool_) {
        case Tool::Eraser:
            return brush_sizes[eraser_size_];
        case Tool::Spray:
            return spray_sizes[spray_size_];
        case Tool::Shapes:
            return line_sizes[line_size_];
        default:
            return brush_sizes[brush_size_];
        }
    }

    void sfx(Sfx which, double volume = 1, double pan = 0) {
        if (!sounds_on_) {
            return;
        }
        if (sounds_.empty()) {
            sounds_ = make_sounds();
        }
        play_sound(sounds_[size_t(which)], volume * .5, pan);
    }

    // The sound's pan follows where it happened on the picture.
    static double pan_of(double x) { return std::clamp((x / pb::W - .5) * 1.2, -.6, .6); }

    void show_hud() {
        hud_until_ = now() + 3500;
        if (!hud_shown_) {
            hud_shown_ = true;
            redraw(Screen::Top);
        }
    }

    void tick_hud() {
        if (!hud_shown_) {
            return;
        }
        const int32_t left = int32_t(hud_until_ - now());
        if (left <= -300) {
            hud_shown_ = false;
            redraw(Screen::Top);
        } else if (left <= 0 && animations()) {
            animate();
            redraw(Screen::Top);
        } else {
            wake_in(std::max(1, int(left)));
        }
    }

    int hud_alpha() const {
        if (mode_ != Mode::Draw && mode_ != Mode::Menu) {
            return 255;
        }
        if (!hud_shown_ || painting_) {
            return 0;
        }
        const int32_t left = int32_t(hud_until_ - now());
        if (left >= 0) {
            return 255;
        }
        return animations() ? std::clamp(255 + int(left) * 255 / 300, 0, 255) : 0;
    }

    // Everything but the picture's own pixels redraws through here: the easel is drawn afresh.
    void refresh() {
        desk_stale_ = true;
        redraw();
    }

    void refresh(Screen s) {
        if (s == Screen::Bottom) {
            desk_stale_ = true;
        } else {
            wall_stale_ = true;
        }
        redraw(s);
    }

    // Picture pixels changed in r: both panels repaint just that part.
    void touched(const pb::Rect& r) {
        desk_dirty_.add(r);
        wall_dirty_.add(r);
        redraw();
    }

    void picture_replaced() {
        desk_stale_ = wall_stale_ = true;
        redraw();
    }

    void changed() {
        dirty_ = true;
        dirty_at_ = now();
        modified_ = long(std::time(nullptr));
        wake_in(1300);
    }

    // ---- undo -------------------------------------------------------------------------------------------------
    static Step grab(const pb::Rect& r, const pb::Pixels& from) {
        Step s;
        s.r = r;
        s.px.resize(size_t(r.w()) * size_t(r.h()));
        for (int y = r.y0; y < r.y1; y++) {
            std::copy_n(from.begin() + long(size_t(y) * pb::W + size_t(r.x0)), r.w(),
                        s.px.begin() + long(size_t(y - r.y0) * size_t(r.w())));
        }
        return s;
    }

    void put_back(const Step& s) {
        if (s.flip) {
            flip_page();
        }
        for (int y = s.r.y0; y < s.r.y1; y++) {
            std::copy_n(s.px.begin() + long(size_t(y - s.r.y0) * size_t(s.r.w())), s.r.w(),
                        pic_.begin() + long(size_t(y) * pb::W + size_t(s.r.x0)));
        }
    }

    static void trim(std::vector<Step>& steps) {
        size_t bytes = 0;
        for (const auto& s : steps) {
            bytes += s.px.size() * 4;
        }
        while (steps.size() > 1 && (steps.size() > undo_steps || bytes > undo_budget)) {
            bytes -= steps.front().px.size() * 4;
            steps.erase(steps.begin());
        }
    }

    // The part `r` of `from` (the picture before a change) as an undo step; a new change forgets what was undone.
    void push_undo(const pb::Rect& r, const pb::Pixels& from) {
        if (r.empty()) {
            return;
        }
        undo_.push_back(grab(r, from));
        trim(undo_);
        redo_.clear();
    }

    void do_undo() {
        finish_fill();
        if (painting_) {
            return;
        }
        if (undo_.empty()) {
            haptic(Haptic::Edge);
            toast(tr("Nothing to undo"), 0);
            return;
        }
        Step s = std::move(undo_.back());
        undo_.pop_back();
        redo_.push_back(grab(s.r, pic_));
        redo_.back().flip = s.flip;
        trim(redo_);
        put_back(s);
        touched(s.r);
        changed();
        haptic(Haptic::Back);
        sfx(Sfx::Undo, .7);
        refresh(Screen::Bottom);
    }

    void do_redo() {
        finish_fill();
        if (painting_) {
            return;
        }
        if (redo_.empty()) {
            haptic(Haptic::Edge);
            toast(tr("Nothing to redo"), 0);
            return;
        }
        Step s = std::move(redo_.back());
        redo_.pop_back();
        undo_.push_back(grab(s.r, pic_));
        undo_.back().flip = s.flip;
        trim(undo_);
        put_back(s);
        touched(s.r);
        changed();
        haptic(Haptic::Back);
        sfx(Sfx::Undo, .7, .3);
        refresh(Screen::Bottom);
    }

    // ---- drawings ---------------------------------------------------------------------------------------------
    // Writes the drawing now if it has changes (before opening another); false when the card did not take it.
    bool save_now() {
        finish_fill();
        finish_job();
        if (autosave_result_.exchange(0) == 2) {
            dirty_ = true;
        }
        if (dirty_) {
            if (gal_.save(id_, pic_, paper_, modified_, seed_, flipped_)) {
                dirty_ = false;
                save_failed_ = false;
            } else {
                save_failed();
            }
        }
        return !dirty_;
    }

    // Before another drawing takes this one's place: false (and said, every time) when that would lose it.
    bool may_leave() {
        const bool said = save_failed_;
        if (save_now()) {
            return true;
        }
        if (said) {
            haptic(Haptic::Error);
            toast(tr("Could not save the drawing"), 3);
        }
        leave_to_draw();
        return false;
    }

    // A full or read-only card: said once, and tried again a while later (the changes stay unsaved, not dropped).
    bool save_failed_ = false;

    void save_failed() {
        dirty_ = true;
        dirty_at_ = now() + 8000;
        if (!save_failed_) {
            save_failed_ = true;
            haptic(Haptic::Error);
            toast(tr("Could not save the drawing"), 3);
        }
        wake_in(400);
    }

    void reset_view() {
        zoom_ = 0;
        pan_x_ = pan_y_ = 0;
        undo_.clear();
        redo_.clear();
        sparks_.clear();
        picture_replaced();
    }

    // A new sheet. Plain paper is written once something is drawn on it; a colouring page (or a photo) at once.
    void fresh(pb::Paper paper, uint32_t seed, bool sound = true) {
        gal_thumbs_.erase(id_); // the drawing being left may have changed since its tile was made
        id_ = gal_.new_id();
        paper_ = paper;
        pb::make_paper(pic_, paper, seed);
        seed_ = seed, flipped_ = false;
        load_page();
        modified_ = long(std::time(nullptr));
        dirty_ = paper == pb::Paper::Mandala || paper == pb::Paper::Shapes;
        dirty_at_ = now();
        reset_view();
        if (sound) {
            sfx(Sfx::Paper);
            haptic(Haptic::Open);
        }
    }

    bool open_drawing(const std::string& id, bool sound = true) {
        pb::Pixels px;
        pb::Paper paper = pb::Paper::White;
        if (!gal_.load(id, px, paper)) {
            if (sound) {
                toast(tr("That drawing could not be read"), 3);
            }
            return false;
        }
        gal_thumbs_.erase(id_); // the drawing being left may have changed since its tile was made
        id_ = id;
        pic_ = std::move(px);
        paper_ = paper;
        pb::Drawing d;
        d.id = id;
        gal_.meta(d);
        modified_ = d.modified;
        seed_ = d.seed, flipped_ = d.flipped;
        load_page();
        dirty_ = false;
        reset_view();
        if (sound) {
            haptic(Haptic::Open);
            sfx(Sfx::Paper, .6);
        }
        return true;
    }

    void load_page() {
        pb::Drawing d;
        d.id = id_, d.paper = paper_, d.seed = seed_;
        const bool flipped = flipped_;
        if (gal_.load_page(d, page_) && flipped) {
            flip_page();
            flipped_ = true;
        }
    }

    void flip_page() {
        flipped_ = !flipped_;
        for (int y = 0; !page_.empty() && y < pb::H; y++) {
            const auto row = page_.begin() + long(size_t(y) * pb::W);
            std::reverse(row, row + pb::W);
        }
    }

    void tick_autosave() {
        if (!dirty_ || painting_ || filling_ || working_ || int32_t(now() - dirty_at_) < 1200) {
            if (dirty_) {
                wake_in(400);
            }
            return;
        }
        dirty_ = false;
        autosave_result_ = 0;
        start_job([this, px = pic_, id = id_, paper = paper_, when = modified_, seed = seed_, flipped = flipped_] {
            const bool ok = gal_.save(id, px, paper, when, seed, flipped);
            if (!ok) {
                std::fprintf(stderr, "paintbox: could not write drawing %s\n", id.c_str());
            }
            autosave_result_ = ok ? 1 : 2;
        });
    }

    // ---- the Album --------------------------------------------------------------------------------------------
    void save_to_album() {
        finish_fill();
        if (album_copy_ == pic_) { // pressed again: the copy is there already, one is enough
            haptic(Haptic::Select);
            toast(tr("Saved to the Album"), 1);
            return;
        }
        album_copy_ = pic_;
        album_result_ = 0;
        const pb::fs::path folder = pb::album_root(data_dir()) / "paintbox";
        start_job([this, px = pic_, folder] { album_result_ = pb::save_to_album(folder, px).empty() ? 2 : 1; });
        haptic(Haptic::Key);
    }

    pb::Pixels album_copy_; // the picture as last copied

    void celebrate() {
        if (!animations()) {
            return;
        }
        std::uniform_real_distribution<double> u(0, 1);
        for (int i = 0; i < 140; i++) {
            Confetto k;
            k.x = u(rng_) * 640;
            k.y = -20 - u(rng_) * 260;
            k.vx = (u(rng_) - .5) * 80;
            k.vy = 260 + u(rng_) * 260;
            k.spin = 4 + u(rng_) * 8;
            k.phase = u(rng_) * 6.28;
            k.life = 2.2 + u(rng_) * 1.2;
            k.colour = i % 7 == 6 ? pb::rainbow(u(rng_)) : pb::paints[size_t(4 + i % 8)];
            confetti_.push_back(k);
        }
        animate();
    }

    // ---- view: picture pixels and the easel's layout ----------------------------------------------------------
    void clamp_pan() {
        const double z = zoom();
        pan_x_ = std::clamp(pan_x_, 0.0, std::max(0.0, pb::W - view_area.w / z));
        pan_y_ = std::clamp(pan_y_, 0.0, std::max(0.0, pb::H - view_area.h / z));
    }

    double pic_x(double lx) const { return pan_x_ + (lx - view_area.x) / zoom(); }

    double pic_y(double ly) const { return pan_y_ + (ly - view_area.y) / zoom(); }

    double lay_x(double px) const { return view_area.x + (px - pan_x_) * zoom(); }

    double lay_y(double py) const { return view_area.y + (py - pan_y_) * zoom(); }

    bool in_view(double lx, double ly) const { return view_area.contains(int(lx), int(ly)); }

    // Zoom to level `z`, the picture point under (lx, ly) staying where it is.
    void set_zoom(int z, double lx, double ly) {
        z = std::clamp(z, 0, zoom_count - 1);
        if (z == zoom_) {
            haptic(Haptic::Edge);
            return;
        }
        const double px = pic_x(lx), py = pic_y(ly);
        zoom_ = z;
        pan_x_ = px - (lx - view_area.x) / zoom();
        pan_y_ = py - (ly - view_area.y) / zoom();
        clamp_pan();
        haptic(Haptic::Detent);
        show_hud();
        save_soon();
        picture_replaced();
    }

    void pan_by(double dx, double dy) {
        const double x = pan_x_, y = pan_y_;
        pan_x_ += dx, pan_y_ += dy;
        clamp_pan();
        if (x != pan_x_ || y != pan_y_) {
            refresh(Screen::Bottom);
            redraw(Screen::Top);
        }
    }

    // ---- tools ------------------------------------------------------------------------------------------------
    void set_tool(Tool t) {
        if (t == Tool::Picker && tool_ != Tool::Picker) {
            tool_before_pick_ = tool_;
        }
        tool_ = t;
        haptic(Haptic::Tick);
        show_hud();
        save_soon();
        refresh();
    }

    void set_ink(int slot) {
        ink_ = std::clamp(slot, 0, pb::slot_count - 1);
        if (tool_ == Tool::Eraser || tool_ == Tool::Picker || tool_ == Tool::Stamps) {
            tool_ = Tool::Brush;
        }
        haptic(Haptic::Tick);
        show_hud();
        save_soon();
        refresh();
    }

    // Bigger or smaller: the size of the tool in hand.
    void step_size(int d) {
        int* size = tool_ == Tool::Eraser   ? &eraser_size_
                    : tool_ == Tool::Spray  ? &spray_size_
                    : tool_ == Tool::Shapes ? &line_size_
                    : tool_ == Tool::Stamps ? &stamp_size_
                                            : &brush_size_;
        const int top = (tool_ == Tool::Spray || tool_ == Tool::Shapes || tool_ == Tool::Stamps) ? 2 : 4;
        const int next = std::clamp(*size + d, 0, top);
        if (next == *size) {
            haptic(Haptic::Edge);
            return;
        }
        *size = next;
        haptic(Haptic::Tick);
        show_hud();
        save_soon();
        refresh();
    }

    // The options strip's next or previous choice (patterns, shapes, stamps).
    void step_option(int d) {
        auto wrap = [&](int v, int n) {
            return ((v + d) % n + n) % n;
        };
        switch (tool_) {
        case Tool::Bucket:
            pattern_ = pb::Pattern(wrap(int(pattern_), int(pb::Pattern::Count)));
            break;
        case Tool::Shapes:
            shape_ = pb::Shape(wrap(int(shape_), int(pb::Shape::Count)));
            break;
        case Tool::Stamps:
            stamp_ = wrap(stamp_, int(photo::stamps.size()));
            break;
        default:
            return step_size(d);
        }
        haptic(Haptic::Tick);
        show_hud();
        save_soon();
        refresh();
    }

    void cycle_sym() {
        sym_ = pb::Sym((int(sym_) + 1) % int(pb::Sym::Count));
        haptic(sym_ == pb::Sym::Off ? Haptic::Off : Haptic::On);
        toast(tr(pb::sym_names[size_t(sym_)]), 0);
        save_soon();
        refresh();
    }

    // ---- painting -------------------------------------------------------------------------------------------------
    int sym_points(double x, double y, double* xs, double* ys) const { return pb::sym_points(sym_, x, y, xs, ys); }

    void begin_at(double lx, double ly) {
        finish_fill();
        const double x = pic_x(lx), y = pic_y(ly);
        last_x_ = x, last_y_ = y;
        switch (tool_) {
        case Tool::Bucket:
            pour(x, y);
            return;
        case Tool::Picker:
            painting_ = true;
            return;
        case Tool::Stamps:
            painting_ = ghost_ = true;
            redraw();
            return;
        default:
            break;
        }
        before_ = pic_;
        painter_.begin(pic_, before_);
        painter_.under = tool_ == Tool::Eraser && !page_.empty() ? &page_ : nullptr;
        painting_ = true;
        stroke_at_ = now(), stroke_x_ = lx, stroke_y_ = ly, stroke_far_ = 0;
        if (tool_ == Tool::Shapes) {
            anchor_x_ = x, anchor_y_ = y;
            return;
        }
        if (tool_ == Tool::Spray) {
            spray_x_ = x, spray_y_ = y, spray_acc_ = 0;
            spray(8);
            return;
        }
        double xs[8], ys[8];
        const uint32_t ink = tool_ == Tool::Eraser ? pb::paper_colour(paper_) : ink_colour();
        for (int k = 0, n = sym_points(x, y, xs, ys); k < n; k++) {
            painter_.dab(xs[k], ys[k], radius(), ink);
        }
        touched(painter_.touched);
    }

    void move_to(double lx, double ly) {
        if (!painting_) {
            return;
        }
        stroke_far_ = std::max(stroke_far_, std::hypot(lx - stroke_x_, ly - stroke_y_));
        const double x = pic_x(lx), y = pic_y(ly);
        if (x == last_x_ && y == last_y_) {
            return;
        }
        switch (tool_) {
        case Tool::Picker:
            last_x_ = x, last_y_ = y;
            redraw();
            return;
        case Tool::Stamps:
            last_x_ = x, last_y_ = y;
            redraw();
            return;
        case Tool::Spray:
            spray_x_ = x, spray_y_ = y;
            spray(int(std::hypot(x - last_x_, y - last_y_) / 3));
            last_x_ = x, last_y_ = y;
            return;
        case Tool::Shapes: {
            const pb::Rect old = painter_.touched;
            painter_.undo_touched();
            draw_shapes(x, y);
            pb::Rect r = old;
            r.add(painter_.touched);
            touched(r);
            last_x_ = x, last_y_ = y;
            return;
        }
        default:
            break;
        }
        const double len = std::hypot(x - last_x_, y - last_y_);
        const bool rainbow = tool_ == Tool::Brush && ink_ == pb::rainbow_slot;
        const uint32_t ink = tool_ == Tool::Eraser ? pb::paper_colour(paper_) : ink_colour();
        double ax[8], ay[8], bx[8], by[8];
        const int n = sym_points(last_x_, last_y_, ax, ay);
        sym_points(x, y, bx, by);
        const pb::Rect before = painter_.touched;
        painter_.touched = {};
        // The rainbow turns along the stroke: a long jump between two samples is painted in short pieces.
        const int pieces = rainbow ? std::max(1, int(std::ceil(len / 6))) : 1;
        for (int p = 0; p < pieces; p++) {
            const double t0 = double(p) / pieces, t1 = double(p + 1) / pieces;
            const uint32_t colour = rainbow ? pb::rainbow(rainbow_t_ + len * t0 / 320) : ink;
            for (int k = 0; k < n; k++) {
                painter_.line(ax[k] + (bx[k] - ax[k]) * t0, ay[k] + (by[k] - ay[k]) * t0, ax[k] + (bx[k] - ax[k]) * t1,
                              ay[k] + (by[k] - ay[k]) * t1, radius(), colour);
            }
        }
        touched(painter_.touched);
        pb::Rect all = before;
        all.add(painter_.touched);
        painter_.touched = all;
        if (rainbow) {
            rainbow_t_ += len / 320;
            glitter(x, y, len);
        }
        last_x_ = x, last_y_ = y;
    }

    void end_at() {
        if (!painting_) {
            return;
        }
        painting_ = false;
        switch (tool_) {
        case Tool::Picker:
            pick(last_x_, last_y_);
            return;
        case Tool::Stamps:
            ghost_ = false;
            stamp_at(last_x_, last_y_);
            return;
        case Tool::Shapes:
            if (std::hypot(last_x_ - anchor_x_, last_y_ - anchor_y_) < 2 && shape_ != pb::Shape::Line) {
                // A tap, not a drag: a shape of a sensible size around the finger.
                const double s = 28 + 12 * line_size_;
                painter_.undo_touched();
                anchor_x_ = last_x_ - s, anchor_y_ = last_y_ - s;
                draw_shapes(last_x_ + s, last_y_ + s);
                touched(painter_.touched);
            }
            if (ink_ == pb::rainbow_slot) {
                rainbow_t_ += .13;
            }
            break;
        default:
            break;
        }
        commit_stroke();
    }

    // The stroke's pixels become an undo step (none when it changed nothing).
    void commit_stroke() {
        const pb::Rect r = painter_.touched;
        bool same = true;
        for (int y = r.y0; y < r.y1 && same; y++) {
            const size_t row = size_t(y) * pb::W;
            same = std::equal(pic_.begin() + long(row + size_t(r.x0)), pic_.begin() + long(row + size_t(r.x1)),
                              before_.begin() + long(row + size_t(r.x0)));
        }
        if (r.empty() || same) {
            refresh(Screen::Bottom);
            return;
        }
        push_undo(r, before_);
        changed();
        refresh(Screen::Bottom); // the undo button wakes
    }

    // A second finger came down mid-stroke: that was the start of a move, not a line.
    void cancel_stroke() {
        if (!painting_) {
            return;
        }
        painting_ = ghost_ = false;
        if (tool_ != Tool::Picker && tool_ != Tool::Stamps) {
            const pb::Rect r = painter_.touched;
            painter_.undo_touched();
            touched(r);
        }
        refresh(Screen::Bottom);
    }

    void draw_shapes(double x, double y) {
        double ax[8], ay[8], bx[8], by[8];
        const int n = sym_points(anchor_x_, anchor_y_, ax, ay);
        sym_points(x, y, bx, by);
        const uint32_t ink = ink_ == pb::rainbow_slot ? pb::rainbow(rainbow_t_) : ink_colour();
        for (int k = 0; k < n; k++) {
            pb::draw_shape(painter_, shape_, ax[k], ay[k], bx[k], by[k], line_sizes[line_size_], filled_, ink);
        }
    }

    // A puff of the spray can: `count` specks inside its circle, more of them near the middle.
    void spray(int count) {
        std::uniform_real_distribution<double> u(0, 1);
        const double r = spray_sizes[spray_size_];
        const pb::Rect before = painter_.touched;
        painter_.touched = {};
        for (int i = 0; i < count; i++) {
            const double a = u(rng_) * 2 * M_PI, d = r * std::pow(u(rng_), .7);
            const double x = spray_x_ + std::cos(a) * d, y = spray_y_ + std::sin(a) * d;
            const uint32_t ink = ink_ == pb::rainbow_slot ? pb::rainbow(rainbow_t_ + u(rng_) * .25) : ink_colour();
            double xs[8], ys[8];
            for (int k = 0, n = sym_points(x, y, xs, ys); k < n; k++) {
                painter_.dab(xs[k], ys[k], .7 + u(rng_) * .5, ink, 150 + int(u(rng_) * 105));
            }
        }
        if (ink_ == pb::rainbow_slot) {
            rainbow_t_ += count / 1500.0;
        }
        touched(painter_.touched);
        pb::Rect all = before;
        all.add(painter_.touched);
        painter_.touched = all;
    }

    // Glitter shed by the rainbow brush.
    void glitter(double x, double y, double len) {
        if (!animations()) {
            return;
        }
        std::uniform_real_distribution<double> u(0, 1);
        glitter_acc_ += len / 14;
        while (glitter_acc_ >= 1) {
            glitter_acc_ -= 1;
            Spark s;
            s.x = x + (u(rng_) - .5) * 16, s.y = y + (u(rng_) - .5) * 16;
            s.vx = (u(rng_) - .5) * 40, s.vy = 20 + u(rng_) * 50;
            s.life = .5 + u(rng_) * .5;
            s.size = 1.5 + u(rng_) * 2;
            s.colour = pb::rainbow(rainbow_t_ + u(rng_) * .3);
            s.twinkle = u(rng_) < .5;
            sparks_.push_back(s);
        }
        animate();
    }

    void burst(double x, double y, int count, uint32_t colour, bool rainbow, double speed = 160) {
        if (!animations()) {
            return;
        }
        std::uniform_real_distribution<double> u(0, 1);
        for (int i = 0; i < count; i++) {
            Spark s;
            const double a = u(rng_) * 2 * M_PI, v = speed * (.4 + u(rng_) * .8);
            s.x = x, s.y = y;
            s.vx = std::cos(a) * v, s.vy = std::sin(a) * v - 60;
            s.life = .45 + u(rng_) * .4;
            s.size = 2 + u(rng_) * 2.5;
            s.colour = rainbow ? pb::rainbow(u(rng_)) : colour;
            s.twinkle = u(rng_) < .4;
            sparks_.push_back(s);
        }
        animate();
    }

    // The bucket: worked out at once, then poured outward from the finger over a third of a second.
    void pour(double x, double y) {
        const pb::Pattern pattern =
            ink_ == pb::rainbow_slot && pattern_ == pb::Pattern::Solid ? pb::Pattern::Rainbow : pattern_;
        pb::Fill f = pb::flood(pic_, int(x), int(y), ink_ == pb::rainbow_slot ? pb::rainbow(0) : ink_colour(), pattern);
        if (f.empty()) {
            haptic(Haptic::Edge);
            return;
        }
        push_undo(f.box, pic_);
        fill_ = std::move(f);
        fill_done_ = 0;
        fill_age_ = 0;
        filling_ = true;
        changed();
        haptic(Haptic::Key);
        sfx(Sfx::Splash, 1, pan_of(x));
        burst(x, y, 14, ink_colour(), ink_ == pb::rainbow_slot || pattern == pb::Pattern::Rainbow, 130);
        if (!animations()) {
            finish_fill();
        } else {
            animate();
        }
        refresh(Screen::Bottom);
    }

    void tick_fill(double dt) {
        if (!filling_) {
            return;
        }
        fill_age_ += dt;
        const double t = std::clamp(fill_age_ / .36, 0.0, 1.0);
        const double reach = (fill_.reach() + 1) * kit::ease_out(t);
        pb::Rect r;
        while (fill_done_ < fill_.index.size() && (t >= 1 || fill_.dist[fill_done_] <= reach)) {
            const uint32_t i = fill_.index[fill_done_];
            pic_[i] = fill_.value[fill_done_];
            const int x = int(i % pb::W), y = int(i / pb::W);
            r.add(x, y, x + 1, y + 1);
            fill_done_++;
        }
        touched(r);
        if (fill_done_ >= fill_.index.size()) {
            filling_ = false;
            fill_ = {};
        } else {
            animate();
        }
    }

    // A pour still spreading lands at once (the next stroke, undo, saving).
    void finish_fill() {
        if (!filling_) {
            return;
        }
        fill_age_ = 1e9;
        tick_fill(0);
    }

    void stamp_at(double x, double y) {
        const int scale = pb::stamp_scales[size_t(stamp_size_)];
        double xs[8], ys[8];
        const int n = sym_points(x, y, xs, ys);
        pb::Rect r;
        for (int k = 0; k < n; k++) {
            r.add(xs[k] - 6 * scale - 1, ys[k] - 6 * scale - 1, xs[k] + 6 * scale + 2, ys[k] + 6 * scale + 2);
        }
        const pb::Rect all = r;
        if (all.empty()) {
            return;
        }
        push_undo(all, pic_);
        for (int k = 0; k < n; k++) {
            pb::place_stamp(pic_, stamp_, scale, xs[k], ys[k]);
            burst(xs[k], ys[k], 8 + 3 * stamp_size_, photo::stamp_tint(stamp_), false, 150);
        }
        touched(all);
        changed();
        haptic(Haptic::Key);
        sfx(Sfx::Pop, 1, pan_of(x));
        pop_age_ = animations() ? 0 : -1;
        pop_x_ = x, pop_y_ = y, pop_stamp_ = stamp_, pop_scale_ = scale;
        refresh(Screen::Bottom);
    }

    void pick(double x, double y) {
        const int ix = std::clamp(int(x), 0, pb::W - 1), iy = std::clamp(int(y), 0, pb::H - 1);
        picked_ = pic_[size_t(iy) * pb::W + size_t(ix)] | 0xFF000000u;
        ink_ = pb::picked_slot;
        tool_ =
            tool_before_pick_ == Tool::Picker || tool_before_pick_ == Tool::Eraser || tool_before_pick_ == Tool::Stamps
                ? Tool::Brush
                : tool_before_pick_;
        haptic(Haptic::Select);
        sfx(Sfx::Pick, 1, pan_of(x));
        burst(x, y, 8, picked_, false, 90);
        show_hud();
        save_soon();
        refresh();
    }

    // ---- whole-picture changes (all undoable) ---------------------------------------------------------------
    void whole(const pb::Pixels& next) {
        finish_fill();
        push_undo(pb::Rect::all(), pic_);
        pic_ = next;
        changed();
        picture_replaced();
    }

    void flip_picture() {
        pb::Pixels next(pic_.size());
        for (int y = 0; y < pb::H; y++) {
            for (int x = 0; x < pb::W; x++) {
                next[size_t(y) * pb::W + size_t(x)] = pic_[size_t(y) * pb::W + size_t(pb::W - 1 - x)];
            }
        }
        whole(next);
        undo_.back().flip = true;
        flip_page();
        haptic(Haptic::Select);
        sfx(Sfx::Paper, .5);
    }

    void clear_picture() {
        whole(page_.empty() ? pb::Pixels(size_t(pb::N), pb::paper_colour(paper_)) : page_);
        haptic(Haptic::Back);
        sfx(Sfx::Paper);
        toast(tr("Cleared. B brings it back"), 0);
    }

    void magic_sparkles() {
        if (!animations()) {
            return;
        }
        std::uniform_real_distribution<double> u(0, 1);
        for (int i = 0; i < 70; i++) {
            Spark s;
            s.x = u(rng_) * pb::W, s.y = u(rng_) * pb::H;
            s.vx = (u(rng_) - .5) * 30, s.vy = -10 - u(rng_) * 40;
            s.life = .5 + u(rng_) * .9;
            s.age = -u(rng_) * .4;
            s.size = 2 + u(rng_) * 3;
            s.colour = u(rng_) < .5 ? 0xFFFFFFFFu : pb::rainbow(u(rng_));
            s.twinkle = true;
            sparks_.push_back(s);
        }
        animate();
    }

    // ---- motion ---------------------------------------------------------------------------------------------
    void tick_motion(double dt) {
        bool moving = false;
        if (!sparks_.empty()) {
            for (auto& s : sparks_) {
                s.age += dt;
                if (s.age > 0) {
                    s.x += s.vx * dt, s.y += s.vy * dt;
                    s.vy += 300 * dt;
                    s.vx *= std::pow(.3, dt);
                }
            }
            sparks_.erase(
                std::remove_if(sparks_.begin(), sparks_.end(), [](const Spark& s) { return s.age >= s.life; }),
                sparks_.end());
            moving = true;
        }
        if (!confetti_.empty()) {
            for (auto& k : confetti_) {
                k.age += dt;
                k.x += (k.vx + std::sin(k.age * 3 + k.phase) * 50) * dt, k.y += k.vy * dt;
                k.vy = std::min(k.vy + 60 * dt, 520.0);
            }
            confetti_.erase(
                std::remove_if(confetti_.begin(), confetti_.end(),
                               [](const Confetto& k) { return k.age >= k.life || k.y > kit::stage_h + 30; }),
                confetti_.end());
            moving = true;
        }
        if (pop_age_ >= 0) {
            pop_age_ += dt;
            if (pop_age_ > .26) {
                pop_age_ = -1;
            }
            moving = true;
        }
        // The spray keeps spraying while the finger rests.
        if (painting_ && tool_ == Tool::Spray) {
            spray_acc_ += dt * (220 + 40 * spray_sizes[spray_size_]);
            if (spray_acc_ >= 1) {
                spray(int(spray_acc_));
                spray_acc_ -= int(spray_acc_);
            }
            moving = true;
        }
        if (moving) {
            animate();
            redraw();
        }
    }

    // Thumbnails made a few at a time, so a list opens at once and fills in.
    void tick_lazy() {
        if (mode_ == Mode::Effects) {
            for (size_t i = 0; i < fx_thumbs_.size(); i++) {
                if (fx_thumbs_[i].empty()) {
                    pb::Pixels out;
                    pb::apply_effect(int(i), pic_, out);
                    fx_thumbs_[i] = pb::shrink(out, pb::thumb_w, pb::thumb_h);
                    animate();
                    redraw(Screen::Bottom);
                    return;
                }
            }
        } else if (mode_ == Mode::Gallery || mode_ == Mode::Confirm) {
            int made = 0;
            for (int i = 0; i < int(drawings_.size()) && made < 2; i++) {
                const Box b = grid_tile(i + 1, gal_list_.offset());
                if (b.y + b.h < grid_top - tile_pitch_y || b.y > grid_top + grid_view + tile_pitch_y) {
                    continue;
                }
                const auto& id = drawings_[size_t(i)].id;
                if (!gal_thumbs_.count(id)) {
                    pb::Pixels t;
                    if (id == id_) {
                        t = pb::shrink(pic_, pb::thumb_w, pb::thumb_h);
                    } else if (!gal_.thumb(id, t)) {
                        t.assign(size_t(pb::thumb_w) * pb::thumb_h, 0xFF808080u);
                    }
                    gal_thumbs_[id] = std::move(t);
                    made++;
                }
            }
            if (made) {
                animate();
                redraw(Screen::Bottom);
            }
        } else if (mode_ == Mode::Photos) {
            int made = 0;
            for (int i = 0; i < int(photos_.size()) && made < 2; i++) {
                const Box b = grid_tile(i, ph_list_.offset());
                if (b.y + b.h < grid_top - tile_pitch_y || b.y > grid_top + grid_view + tile_pitch_y) {
                    continue;
                }
                const auto key = photos_[size_t(i)].path.string();
                if (!ph_thumbs_.count(key)) {
                    pb::Pixels t;
                    if (!pb::photo_thumb(photos_[size_t(i)], t)) {
                        t.assign(size_t(pb::thumb_w) * pb::thumb_h, 0xFF808080u);
                    }
                    ph_thumbs_[key] = std::move(t);
                    made++;
                }
            }
            if (made) {
                animate();
                redraw(Screen::Bottom);
            }
        } else if (mode_ == Mode::NewSheet) {
            for (size_t i = 0; i < new_thumbs_.size(); i++) {
                if (new_thumbs_[i].empty()) {
                    pb::Pixels px;
                    pb::make_paper(px, pb::Paper(i), new_seed_ + uint32_t(i));
                    new_thumbs_[i] = pb::shrink(px, pb::thumb_w, pb::thumb_h);
                    if (int(i) == new_sel_) {
                        new_preview_ = std::move(px);
                        new_preview_of_ = int(i);
                        redraw(Screen::Top);
                    }
                    animate();
                    redraw(Screen::Bottom);
                    return;
                }
            }
        }
    }

    // ---- widgets on the easel ---------------------------------------------------------------------------------
    struct Opt {
        int kind = 0; // 0 brush/eraser size, 1 spray size, 2 pattern, 3 shape, 4 filled, 5 line size, 6 stamp size
        int value = 0;
        Box box;
    };

    std::vector<Opt> options() const {
        std::vector<Opt> out;
        auto row = [&](int kind, int count, int x, int w, int gap) {
            for (int i = 0; i < count; i++) {
                out.push_back({kind, i, {x + i * (w + gap), strip_y, w, strip_h}});
            }
        };
        switch (tool_) {
        case Tool::Brush:
        case Tool::Eraser:
            row(0, 5, 8, 92, 6);
            break;
        case Tool::Spray:
            row(1, 3, 8, 150, 8);
            break;
        case Tool::Bucket:
            row(2, int(pb::Pattern::Count), 8, 118, 8);
            break;
        case Tool::Shapes:
            row(3, int(pb::Shape::Count), 8, 66, 4);
            out.push_back({4, 0, {360, strip_y, 100, strip_h}});
            row(5, 3, 468, 52, 4);
            break;
        case Tool::Stamps:
            row(6, 3, 8, 150, 8);
            break;
        default:
            break;
        }
        return out;
    }

    bool option_on(const Opt& o) const {
        switch (o.kind) {
        case 0:
            return o.value == (tool_ == Tool::Eraser ? eraser_size_ : brush_size_);
        case 1:
            return o.value == spray_size_;
        case 2:
            return o.value == int(pattern_);
        case 3:
            return o.value == int(shape_);
        case 4:
            return filled_;
        case 5:
            return o.value == line_size_;
        default:
            return o.value == stamp_size_;
        }
    }

    void choose_option(const Opt& o) {
        switch (o.kind) {
        case 0:
            (tool_ == Tool::Eraser ? eraser_size_ : brush_size_) = o.value;
            break;
        case 1:
            spray_size_ = o.value;
            break;
        case 2:
            pattern_ = pb::Pattern(o.value);
            break;
        case 3:
            shape_ = pb::Shape(o.value);
            break;
        case 4:
            filled_ = !filled_;
            break;
        case 5:
            line_size_ = o.value;
            break;
        default:
            stamp_size_ = o.value;
            break;
        }
        haptic(Haptic::Tick);
        show_hud();
        save_soon();
        refresh();
    }

    int widget_at(int x, int y) const {
        for (int i = 0; i < rail_buttons; i++) {
            Box b = rail_box(i);
            b.x -= 2, b.w += 4, b.y -= 2, b.h += 4;
            if (b.contains(x, y)) {
                return WRail0 + i;
            }
        }
        const auto opts = options();
        for (size_t i = 0; i < opts.size(); i++) {
            Box b = opts[i].box;
            b.y -= 3, b.h += 5;
            if (b.contains(x, y)) {
                return WOpt0 + int(i);
            }
        }
        const int count = tool_ == Tool::Stamps ? int(photo::stamps.size()) : pb::slot_count;
        for (int i = 0; i < count; i++) {
            Box b = tool_ == Tool::Stamps ? stamp_box(i) : swatch_box(i);
            b.x -= 1, b.w += 2, b.y -= 2, b.h += 6;
            if (b.contains(x, y)) {
                return WSwatch0 + i;
            }
        }
        return WNone;
    }

    void activate(int w) {
        if (w >= WRail0 && w < WRail0 + rail_buttons) {
            const int i = w - WRail0;
            if (i < tool_count) {
                set_tool(Tool(i));
            } else if (i == RMirror) {
                cycle_sym();
            } else if (i == RUndo) {
                do_undo();
            } else if (i == RRedo) {
                do_redo();
            } else if (i == RZoom) {
                set_zoom(zoom_ + 1 >= zoom_count ? 0 : zoom_ + 1, view_area.x + view_area.w / 2.0,
                         view_area.y + view_area.h / 2.0);
            } else if (i == RMenu) {
                open_menu(false);
            }
        } else if (w >= WOpt0 && w < WSwatch0) {
            const auto opts = options();
            if (size_t(w - WOpt0) < opts.size()) {
                choose_option(opts[size_t(w - WOpt0)]);
            }
        } else if (w >= WSwatch0 && w < WMenu0) {
            if (tool_ == Tool::Stamps) {
                stamp_ = w - WSwatch0;
                haptic(Haptic::Tick);
                show_hud();
                save_soon();
                refresh();
            } else {
                set_ink(w - WSwatch0);
            }
        }
    }

    // The stroke finger's samples this step, every one of them (a fast curve stays a curve), else where it is now.
    void follow(const kit::Input& in) {
        bool any = false;
        for (const auto& p : in.touches) {
            if (p.finger == finger_ && p.phase != 0) {
                move_to(p.x, p.y), any = true;
            }
        }
        if (!any && (in.touch.down || in.touch.ended)) {
            move_to(in.touch.x, in.touch.y);
        }
    }

    void draw_input(const kit::Input& in, double) {
        const auto& t = in.touch;
        // Two fingers on the easel: move the picture about, pinch to zoom.
        if (in.fingers.size() >= 2) {
            double cx = 0, cy = 0;
            for (const auto& f : in.fingers) {
                cx += f.x, cy += f.y;
            }
            cx /= double(in.fingers.size()), cy /= double(in.fingers.size());
            const double dist = std::hypot(in.fingers[0].x - in.fingers[1].x, in.fingers[0].y - in.fingers[1].y);
            if (!two_) {
                if (in_view(cx, cy) &&
                    (!painting_ || tool_ == Tool::Picker || tool_ == Tool::Stamps || stroke_young())) {
                    two_ = true;
                    two_cx_ = cx, two_cy_ = cy, two_dist_ = std::max(1.0, dist);
                    cancel_stroke();
                    if (pressed_ != WNone) {
                        pressed_ = WNone, refresh(Screen::Bottom);
                    }
                }
            } else {
                if (dist > two_dist_ * 1.4) {
                    set_zoom(zoom_ + 1, cx, cy), two_dist_ = dist;
                } else if (dist < two_dist_ / 1.4) {
                    set_zoom(zoom_ - 1, cx, cy), two_dist_ = dist;
                }
                pan_by(-(cx - two_cx_) / zoom(), -(cy - two_cy_) / zoom());
                two_cx_ = cx, two_cy_ = cy;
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
            if (in_view(t.start_x, t.start_y)) {
                finger_ = in.fingers.empty() ? -1 : in.fingers.front().finger;
                for (const auto& p : in.touches) {
                    if (p.phase == 0) {
                        finger_ = p.finger;
                        break;
                    }
                }
                begin_at(t.start_x, t.start_y);
            } else {
                pressed_ = widget_at(t.start_x, t.start_y);
                if (pressed_ != WNone) {
                    haptic(Haptic::Tick);
                }
                refresh(Screen::Bottom);
            }
        }
        if (painting_) {
            follow(in);
        }
        if (t.ended) {
            if (painting_) {
                end_at();
            } else if (pressed_ != WNone) {
                const int w = pressed_;
                pressed_ = WNone;
                if (widget_at(t.x, t.y) == w) {
                    activate(w);
                }
                refresh(Screen::Bottom);
            }
        }
        if (painting_) {
            return; // buttons wait for the brush to lift
        }
        if (in.pressed(Button::A)) {
            save_to_album();
        }
        if (in.pressed(Button::B)) {
            do_undo();
        }
        if (in.pressed(Button::X)) {
            do_redo();
        }
        if (in.pressed(Button::Y)) {
            // The picker is a tap away, not in the cycle: from it, Y goes back to the first tool.
            set_tool(tool_ == Tool::Picker ? Tool::Brush : Tool((int(tool_) + 1) % (tool_count - 1)));
        }
        if (in.pressed(Button::L) || in.pressed(Button::R)) {
            const int d = in.pressed(Button::R) ? 1 : -1;
            if (tool_ == Tool::Stamps) {
                step_option(d);
            } else {
                set_ink((ink_ + d + pb::slot_count) % pb::slot_count);
            }
        }
        if (zoom_ > 0) {
            // Zoomed in: the D-pad moves the picture under the easel, a quarter of it a press.
            const double sx = view_area.w / zoom() / 4, sy = view_area.h / zoom() / 4;
            if (in.pressed(Button::Left)) {
                pan_by(-sx, 0);
            }
            if (in.pressed(Button::Right)) {
                pan_by(sx, 0);
            }
            if (in.pressed(Button::Up)) {
                pan_by(0, -sy);
            }
            if (in.pressed(Button::Down)) {
                pan_by(0, sy);
            }
        } else {
            if (in.pressed(Button::Up)) {
                step_size(1);
            }
            if (in.pressed(Button::Down)) {
                step_size(-1);
            }
            if (in.pressed(Button::Left)) {
                step_option(-1);
            }
            if (in.pressed(Button::Right)) {
                step_option(1);
            }
        }
        if (in.pressed(Button::Select)) {
            set_zoom(zoom_ + 1 >= zoom_count ? 0 : zoom_ + 1, view_area.x + view_area.w / 2.0,
                     view_area.y + view_area.h / 2.0);
        }
        if (in.pressed(Button::Start)) {
            open_menu(true);
        }
    }

    // ---- the menu -------------------------------------------------------------------------------------------
    std::string menu_label(int i) const {
        static const char* labels[menu_items] = {"New drawing",
                                                 "My drawings",
                                                 "Save to Album",
                                                 "Magic effects",
                                                 "Paint on a photo",
                                                 "Flip picture",
                                                 "Clear picture",
                                                 "",
                                                 "Close"};
        if (i == 7) {
            return sounds_on_ ? "Sounds: On" : "Sounds: Off";
        }
        return labels[i];
    }

    void open_menu(bool focus) {
        finish_fill();
        mode_ = Mode::Menu;
        menu_focus_ = focus ? 2 : menu_focus_;
        menu_focus_shown_ = focus;
        haptic(Haptic::Open);
        show_hud();
        refresh();
    }

    void close_menu() {
        mode_ = Mode::Draw;
        haptic(Haptic::Back);
        refresh();
    }

    void menu_do(int i) {
        mode_ = Mode::Draw;
        switch (i) {
        case 0:
            open_new();
            return;
        case 1:
            open_gallery();
            return;
        case 2:
            refresh();
            save_to_album();
            return;
        case 3:
            open_effects();
            return;
        case 4:
            open_photos();
            return;
        case 5:
            flip_picture();
            break;
        case 6:
            clear_picture();
            break;
        case 7:
            sounds_on_ = !sounds_on_;
            if (sounds_on_) {
                sfx(Sfx::Pick);
            }
            haptic(sounds_on_ ? Haptic::On : Haptic::Off);
            save_soon();
            mode_ = Mode::Menu;
            break;
        default:
            haptic(Haptic::Back);
            break;
        }
        refresh();
    }

    void menu_input(const kit::Input& in) {
        const auto& t = in.touch;
        if (t.began) {
            pressed_ = WNone;
            for (int i = 0; i < menu_items; i++) {
                if (menu_item_box(i).contains(t.start_x, t.start_y)) {
                    pressed_ = WMenu0 + i;
                    haptic(Haptic::Tick);
                }
            }
            menu_focus_shown_ = false;
            refresh(Screen::Bottom);
        }
        if (t.ended) {
            const int w = pressed_;
            pressed_ = WNone;
            if (w >= WMenu0 && menu_item_box(w - WMenu0).contains(t.x, t.y)) {
                menu_do(w - WMenu0);
                return;
            }
            if (w == WNone && !Box{16, 40, 608, 420}.contains(t.start_x, t.start_y)) {
                close_menu(); // a tap outside the card
                return;
            }
            refresh(Screen::Bottom);
        }
        if (in.pressed(Button::B) || in.pressed(Button::Start)) {
            close_menu();
            return;
        }
        const int cols = 3;
        auto move = [&](int d) {
            menu_focus_ = std::clamp(menu_focus_ + d, 0, menu_items - 1);
            menu_focus_shown_ = true;
            haptic(Haptic::Tick);
            refresh(Screen::Bottom);
        };
        if (in.pressed(Button::Left) && menu_focus_ % cols) {
            move(-1);
        }
        if (in.pressed(Button::Right) && menu_focus_ % cols < cols - 1) {
            move(1);
        }
        if (in.pressed(Button::Up) && menu_focus_ >= cols) {
            move(-cols);
        }
        if (in.pressed(Button::Down) && menu_focus_ + cols < menu_items) {
            move(cols);
        }
        if (in.pressed(Button::A)) {
            menu_do(menu_focus_);
        }
    }

    // ---- magic effects --------------------------------------------------------------------------------------
    void open_effects() {
        finish_fill();
        mode_ = Mode::Effects;
        fx_preview_of_ = -1; // the picture may have changed since the last preview (or be another drawing)
        fx_thumbs_.assign(pb::effect_count, {});
        select_effect(fx_sel_);
        haptic(Haptic::Open);
        refresh();
    }

    void select_effect(int i) {
        fx_sel_ = std::clamp(i, 0, pb::effect_count - 1);
        if (fx_preview_of_ != fx_sel_ || fx_preview_.size() != pic_.size()) {
            pb::apply_effect(fx_sel_, pic_, fx_preview_);
            fx_preview_of_ = fx_sel_;
        }
        redraw();
    }

    void apply_effect() {
        select_effect(fx_sel_);
        mode_ = Mode::Draw;
        whole(fx_preview_);
        fx_preview_of_ = -1;
        haptic(Haptic::Select);
        sfx(Sfx::Magic);
        magic_sparkles();
        refresh();
    }

    void effects_input(const kit::Input& in) {
        const auto& t = in.touch;
        if (t.began) {
            pressed_ = WNone;
            for (int i = 0; i < pb::effect_count; i++) {
                if (effect_tile(i).contains(t.start_x, t.start_y)) {
                    pressed_ = WTile0 + i;
                }
            }
            if (back_button.contains(t.start_x, t.start_y)) {
                pressed_ = WBack;
            }
            if (apply_button.contains(t.start_x, t.start_y)) {
                pressed_ = WApply;
            }
            if (pressed_ != WNone) {
                haptic(Haptic::Tick);
            }
            refresh(Screen::Bottom);
        }
        if (t.ended && pressed_ != WNone) {
            const int w = pressed_;
            pressed_ = WNone;
            if (w == WBack && back_button.contains(t.x, t.y)) {
                return leave_to_draw();
            }
            if (w == WApply && apply_button.contains(t.x, t.y)) {
                return apply_effect();
            }
            if (w >= WTile0 && effect_tile(w - WTile0).contains(t.x, t.y)) {
                if (w - WTile0 == fx_sel_) {
                    return apply_effect(); // the chosen one again: use it
                }
                select_effect(w - WTile0);
            }
            refresh(Screen::Bottom);
        }
        if (in.pressed(Button::B)) {
            return leave_to_draw();
        }
        if (in.pressed(Button::A)) {
            return apply_effect();
        }
        int d = 0;
        if (in.pressed(Button::Left) && fx_sel_ % 3) {
            d = -1;
        }
        if (in.pressed(Button::Right) && fx_sel_ % 3 < 2) {
            d = 1;
        }
        if (in.pressed(Button::Up) && fx_sel_ >= 3) {
            d = -3;
        }
        if (in.pressed(Button::Down) && fx_sel_ + 3 < pb::effect_count) {
            d = 3;
        }
        if (d) {
            haptic(Haptic::Tick);
            select_effect(fx_sel_ + d);
            refresh(Screen::Bottom);
        }
    }

    void leave_to_draw() {
        mode_ = Mode::Draw;
        pressed_ = WNone;
        haptic(Haptic::Back);
        show_hud();
        refresh();
    }

    // ---- my drawings ----------------------------------------------------------------------------------------
    // The grid's first tile is New drawing, then the drawings, newest first.
    void open_gallery() {
        save_now();
        drawings_ = gal_.list();
        if (std::none_of(drawings_.begin(), drawings_.end(), [&](const pb::Drawing& d) { return d.id == id_; })) {
            // A fresh sheet nothing was drawn on yet: shown first, though it is not written until it is.
            pb::Drawing d;
            d.id = id_, d.modified = modified_, d.paper = paper_;
            drawings_.insert(drawings_.begin(), d);
        }
        gal_thumbs_.erase(id_);
        gal_sel_ = 1;
        for (int i = 0; i < int(drawings_.size()); i++) {
            if (drawings_[size_t(i)].id == id_) {
                gal_sel_ = i + 1;
            }
        }
        gal_list_.max = std::max(0, ((int(drawings_.size()) + 1 + 2) / 3) * tile_pitch_y + 8 - grid_view);
        gal_list_.to(scroll_for(gal_sel_, gal_list_), now(), false);
        mode_ = Mode::Gallery;
        gal_preview_id_.clear();
        select_drawing(gal_sel_, false);
        haptic(Haptic::Open);
        refresh();
    }

    static int scroll_for(int tile, const kit::Scroller& list) {
        const int row_y = (tile / 3) * tile_pitch_y;
        int s = list.scroll;
        if (row_y < s) {
            s = row_y;
        } else if (row_y + tile_pitch_y > s + grid_view) {
            s = row_y + tile_pitch_y - grid_view + 6;
        }
        return std::clamp(s, 0, list.max);
    }

    void select_drawing(int i, bool glide) {
        gal_sel_ = std::clamp(i, 0, int(drawings_.size()));
        if (glide) {
            gal_list_.to(scroll_for(gal_sel_, gal_list_), now(), animations());
        }
        if (gal_sel_ >= 1) {
            const auto& id = drawings_[size_t(gal_sel_ - 1)].id;
            if (id != gal_preview_id_) {
                gal_preview_id_ = id;
                pb::Paper paper;
                if (id == id_) {
                    gal_preview_ = pic_;
                } else if (!gal_.load(id, gal_preview_, paper)) {
                    gal_preview_.clear();
                }
            }
        }
        redraw();
    }

    void gallery_open_selected() {
        if (gal_sel_ == 0) {
            return open_new();
        }
        const auto id = drawings_[size_t(gal_sel_ - 1)].id;
        if (id != id_ && !may_leave()) {
            return;
        }
        mode_ = Mode::Draw;
        if (id != id_) {
            open_drawing(id);
        } else {
            haptic(Haptic::Select);
        }
        show_hud();
        refresh();
    }

    void ask_delete() {
        if (gal_sel_ < 1) {
            haptic(Haptic::Edge);
            return;
        }
        confirm_id_ = drawings_[size_t(gal_sel_ - 1)].id;
        mode_ = Mode::Confirm;
        haptic(Haptic::Hold);
        refresh();
    }

    void delete_drawing() {
        finish_job();
        if (!gal_.remove(confirm_id_)) {
            mode_ = Mode::Gallery;
            haptic(Haptic::Error);
            toast(tr("That did not work"), 3);
            refresh();
            return;
        }
        gal_thumbs_.erase(confirm_id_);
        if (confirm_id_ == id_) {
            dirty_ = false;
            fresh(pb::Paper::White, 0, false);
        }
        haptic(Haptic::Back);
        toast(tr("Drawing deleted"), 0);
        open_gallery();
        select_drawing(std::min(gal_sel_, int(drawings_.size())), true);
    }

    // Drag the list, tap a tile (again to open it), or the buttons along the foot.
    template <typename Activate>
    bool grid_touch(const kit::Input& in, kit::Scroller& list, int tiles, int& sel, int action_count,
                    Activate on_action, const std::function<void(int)>& select) {
        const auto& t = in.touch;
        if (t.began) {
            pressed_ = WNone;
            touch_list_ = false;
            for (int i = 0; i < action_count; i++) {
                if (action_box(i, action_count).contains(t.start_x, t.start_y)) {
                    pressed_ = WAction0 + i;
                    haptic(Haptic::Tick);
                }
            }
            refresh(Screen::Bottom);
        }
        if (pressed_ == WNone && t.start_y >= grid_top && t.start_y < grid_top + grid_view && list.touch(in, now())) {
            touch_list_ = true;
        }
        if (list.step(now())) {
            animate();
            redraw(Screen::Bottom);
        }
        if (t.ended) {
            const int w = pressed_;
            pressed_ = WNone;
            if (w >= WAction0 && action_box(w - WAction0, action_count).contains(t.x, t.y)) {
                on_action(w - WAction0);
                return true;
            }
            if (w == WNone && !touch_list_ && t.tap() && t.y >= grid_top && t.y < grid_top + grid_view) {
                for (int i = 0; i < tiles; i++) {
                    if (grid_tile(i, list.offset()).contains(t.x, t.y)) {
                        if (i == sel) {
                            on_action(action_count - 1); // the chosen one again: the main action
                            return true;
                        }
                        haptic(Haptic::Tick);
                        select(i);
                    }
                }
            }
            touch_list_ = false;
            refresh(Screen::Bottom);
        }
        int d = 0;
        if (in.pressed(Button::Left) && sel % 3) {
            d = -1;
        }
        if (in.pressed(Button::Right) && sel % 3 < 2 && sel + 1 < tiles) {
            d = 1;
        }
        if (in.pressed(Button::Up) && sel >= 3) {
            d = -3;
        }
        if (in.pressed(Button::Down)) {
            d = sel + 3 < tiles ? 3 : (sel / 3 < (tiles - 1) / 3 ? tiles - 1 - sel : 0);
        }
        if (d) {
            haptic(Haptic::Tick);
            select(sel + d);
            list.to(scroll_for(sel, list), now(), animations());
            refresh(Screen::Bottom);
        }
        return false;
    }

    void gallery_input(const kit::Input& in) {
        if (grid_touch(
                in, gal_list_, int(drawings_.size()) + 1, gal_sel_, 4,
                [&](int a) {
                    if (a == 0) {
                        open_new();
                    } else if (a == 1) {
                        ask_delete();
                    } else if (a == 2) {
                        leave_to_draw();
                    } else {
                        gallery_open_selected();
                    }
                },
                [&](int i) { select_drawing(i, false); })) {
            return;
        }
        if (in.pressed(Button::A)) {
            return gallery_open_selected();
        }
        if (in.pressed(Button::B)) {
            return leave_to_draw();
        }
        if (in.pressed(Button::X)) {
            return open_new();
        }
        if (in.pressed(Button::Y)) {
            ask_delete();
        }
    }

    Box confirm_button(int i) const { return {i ? 332 : 92, 300, 216, 64}; } // 0 Keep, 1 Delete

    void confirm_input(const kit::Input& in) {
        const auto& t = in.touch;
        if (t.began) {
            pressed_ = WNone;
            for (int i = 0; i < 2; i++) {
                if (confirm_button(i).contains(t.start_x, t.start_y)) {
                    pressed_ = WAction0 + i;
                    haptic(Haptic::Tick);
                }
            }
        }
        if (t.ended) {
            const int w = pressed_;
            pressed_ = WNone;
            if (w == WAction0 + 1 && confirm_button(1).contains(t.x, t.y)) {
                return delete_drawing();
            }
            if (w == WAction0 && confirm_button(0).contains(t.x, t.y)) {
                mode_ = Mode::Gallery;
                haptic(Haptic::Back);
                refresh();
                return;
            }
        }
        if (in.pressed(Button::A)) {
            return delete_drawing();
        }
        if (in.pressed(Button::B)) {
            mode_ = Mode::Gallery;
            haptic(Haptic::Back);
            refresh();
        }
    }

    // ---- paint on a photo -----------------------------------------------------------------------------------
    void open_photos() {
        save_now();
        photos_ = pb::list_photos(pb::album_root(data_dir()));
        ph_sel_ = 0;
        ph_list_.max = std::max(0, ((int(photos_.size()) + 2) / 3) * tile_pitch_y + 8 - grid_view);
        ph_list_.to(0, now(), false);
        ph_preview_of_ = -1;
        mode_ = Mode::Photos;
        select_photo(0);
        haptic(Haptic::Open);
        refresh();
    }

    void select_photo(int i) {
        if (photos_.empty()) {
            redraw();
            return;
        }
        ph_sel_ = std::clamp(i, 0, int(photos_.size()) - 1);
        if (ph_preview_of_ != ph_sel_) {
            ph_preview_of_ = ph_sel_;
            ph_lower_ = false;
            load_photo_preview();
        }
        redraw();
    }

    void load_photo_preview() {
        std::vector<uint8_t> bytes;
        int w = 0, h = 0, comps = 0;
        // Its size is enough here (load_photo decodes it once, below).
        ph_stacked_ = pb::read_file(photos_[size_t(ph_sel_)].path, bytes) &&
                      stbi_info_from_memory(bytes.data(), int(bytes.size()), &w, &h, &comps) && pb::stacked(w, h);
        if (!pb::load_photo(photos_[size_t(ph_sel_)].path, ph_lower_, ph_preview_)) {
            ph_preview_.clear();
        }
    }

    void paint_on_photo() {
        if (photos_.empty() || ph_preview_.size() != size_t(pb::N)) {
            haptic(Haptic::Error);
            return;
        }
        if (!may_leave()) {
            return;
        }
        id_ = gal_.new_id();
        paper_ = pb::Paper::White;
        pic_ = page_ = ph_preview_;
        seed_ = 0, flipped_ = false;
        gal_.save_page(id_, page_); // when it cannot be written, the picture's own save says so
        modified_ = long(std::time(nullptr));
        dirty_ = true;
        dirty_at_ = now();
        mode_ = Mode::Draw;
        reset_view();
        haptic(Haptic::Open);
        sfx(Sfx::Paper);
        show_hud();
        refresh();
    }

    void photos_input(const kit::Input& in) {
        if (grid_touch(
                in, ph_list_, int(photos_.size()), ph_sel_, 3,
                [&](int a) {
                    if (a == 0) {
                        leave_to_draw();
                    } else if (a == 1) {
                        switch_photo_screen();
                    } else {
                        paint_on_photo();
                    }
                },
                [&](int i) { select_photo(i); })) {
            return;
        }
        if (in.pressed(Button::A)) {
            return paint_on_photo();
        }
        if (in.pressed(Button::B)) {
            return leave_to_draw();
        }
        if (in.pressed(Button::Y)) {
            switch_photo_screen();
        }
    }

    void switch_photo_screen() {
        if (!ph_stacked_) {
            haptic(Haptic::Edge);
            return;
        }
        ph_lower_ = !ph_lower_;
        load_photo_preview();
        haptic(Haptic::Tick);
        refresh();
    }

    // ---- new paper ------------------------------------------------------------------------------------------
    void open_new() {
        save_now();
        mode_ = Mode::NewSheet;
        new_seed_ = uint32_t(std::time(nullptr)) * 2654435761u + now();
        new_thumbs_.assign(size_t(pb::Paper::Count), {});
        new_preview_of_ = -1;
        new_preview_.clear();
        select_paper(new_sel_);
        haptic(Haptic::Open);
        refresh();
    }

    void select_paper(int i) {
        new_sel_ = std::clamp(i, 0, int(pb::Paper::Count) - 1);
        if (new_preview_of_ != new_sel_) {
            pb::make_paper(new_preview_, pb::Paper(new_sel_), new_seed_ + uint32_t(new_sel_));
            new_preview_of_ = new_sel_;
        }
        redraw();
    }

    // Another mandala or shape party (Y): a new seed for the one chosen.
    void reroll() {
        if (new_sel_ < int(pb::Paper::Mandala)) {
            haptic(Haptic::Edge);
            return;
        }
        new_seed_ += 7919;
        new_thumbs_[size_t(new_sel_)].clear();
        new_thumbs_[size_t(pb::Paper::Mandala)].clear();
        new_thumbs_[size_t(pb::Paper::Shapes)].clear();
        new_preview_of_ = -1;
        select_paper(new_sel_);
        haptic(Haptic::Tick);
        sfx(Sfx::Magic, .6);
        refresh();
    }

    void create_sheet() {
        if (!may_leave()) {
            return;
        }
        mode_ = Mode::Draw;
        fresh(pb::Paper(new_sel_), new_seed_ + uint32_t(new_sel_));
        magic_sparkles();
        show_hud();
        refresh();
    }

    void new_input(const kit::Input& in) {
        const auto& t = in.touch;
        const int n = int(pb::Paper::Count);
        if (t.began) {
            pressed_ = WNone;
            for (int i = 0; i < n; i++) {
                if (paper_tile(i).contains(t.start_x, t.start_y)) {
                    pressed_ = WTile0 + i;
                }
            }
            if (back_button.contains(t.start_x, t.start_y)) {
                pressed_ = WBack;
            }
            if (apply_button.contains(t.start_x, t.start_y)) {
                pressed_ = WApply;
            }
            if (pressed_ != WNone) {
                haptic(Haptic::Tick);
            }
            refresh(Screen::Bottom);
        }
        if (t.ended && pressed_ != WNone) {
            const int w = pressed_;
            pressed_ = WNone;
            if (w == WBack && back_button.contains(t.x, t.y)) {
                return leave_to_draw();
            }
            if (w == WApply && apply_button.contains(t.x, t.y)) {
                return create_sheet();
            }
            if (w >= WTile0 && paper_tile(w - WTile0).contains(t.x, t.y)) {
                if (w - WTile0 == new_sel_) {
                    return create_sheet();
                }
                select_paper(w - WTile0);
            }
            refresh(Screen::Bottom);
        }
        if (in.pressed(Button::B)) {
            return leave_to_draw();
        }
        if (in.pressed(Button::A)) {
            return create_sheet();
        }
        if (in.pressed(Button::Y)) {
            return reroll();
        }
        int d = 0;
        if (in.pressed(Button::Left) && new_sel_ % 3) {
            d = -1;
        }
        if (in.pressed(Button::Right) && new_sel_ % 3 < 2) {
            d = 1;
        }
        if (in.pressed(Button::Up) && new_sel_ >= 3) {
            d = -3;
        }
        if (in.pressed(Button::Down) && new_sel_ + 3 < n) {
            d = 3;
        }
        if (d) {
            haptic(Haptic::Tick);
            select_paper(new_sel_ + d);
            refresh(Screen::Bottom);
        }
    }

    // ---- scripts (tests) ------------------------------------------------------------------------------------
    static std::vector<std::pair<double, double>> points(const std::string& s) {
        std::vector<std::pair<double, double>> out;
        size_t at = 0;
        while (at < s.size()) {
            const size_t end = s.find(' ', at);
            const std::string p = s.substr(at, end == std::string::npos ? std::string::npos : end - at);
            const size_t comma = p.find(',');
            if (comma != std::string::npos) {
                out.emplace_back(std::atof(p.substr(0, comma).c_str()), std::atof(p.substr(comma + 1).c_str()));
            }
            if (end == std::string::npos) {
                break;
            }
            at = end + 1;
        }
        return out;
    }

    void run_script(const std::string& all) {
        size_t at = 0;
        while (at <= all.size()) {
            size_t end = all.find(';', at);
            if (end == std::string::npos) {
                end = all.size();
            }
            std::string cmd = all.substr(at, end - at);
            at = end + 1;
            while (!cmd.empty() && cmd.front() == ' ') {
                cmd.erase(cmd.begin());
            }
            const size_t sp = cmd.find(' ');
            const std::string word = cmd.substr(0, sp), rest = sp == std::string::npos ? "" : cmd.substr(sp + 1);
            const int n = std::atoi(rest.c_str());
            const auto pts = points(rest);
            if (word == "stroke" || word == "shape" || word == "stamp-at" || word == "pick" || word == "fill") {
                if (word == "fill") {
                    set_tool_quiet(Tool::Bucket);
                } else if (word == "stamp-at") {
                    set_tool_quiet(Tool::Stamps);
                } else if (word == "pick") {
                    set_tool_quiet(Tool::Picker);
                } else if (word == "shape") {
                    set_tool_quiet(Tool::Shapes);
                }
                if (pts.empty()) {
                    continue;
                }
                begin_at(pts[0].first, pts[0].second);
                for (size_t i = 1; i < pts.size(); i++) {
                    move_to(pts[i].first, pts[i].second);
                }
                end_at();
                finish_fill();
            } else if (word == "spray" && !pts.empty()) {
                set_tool_quiet(Tool::Spray);
                begin_at(pts[0].first, pts[0].second);
                const size_t space = rest.find(' ');
                spray(space == std::string::npos ? 200 : std::atoi(rest.c_str() + space + 1));
                end_at();
            } else if (word == "tool") {
                for (int i = 0; i < tool_count; i++) {
                    std::string name = tool_names[i];
                    std::transform(name.begin(), name.end(), name.begin(), ::tolower);
                    if (name.rfind(rest, 0) == 0) {
                        set_tool_quiet(Tool(i));
                    }
                }
            } else if (word == "ink") {
                ink_ = std::clamp(n, 0, pb::slot_count - 1);
            } else if (word == "size") {
                brush_size_ = eraser_size_ = std::clamp(n, 0, 4);
                spray_size_ = line_size_ = stamp_size_ = std::clamp(n, 0, 2);
            } else if (word == "pattern") {
                pattern_ = pb::Pattern(std::clamp(n, 0, int(pb::Pattern::Count) - 1));
            } else if (word == "shape-kind") {
                shape_ = pb::Shape(std::clamp(n, 0, int(pb::Shape::Count) - 1));
            } else if (word == "filled") {
                filled_ = n != 0;
            } else if (word == "stamp") {
                stamp_ = std::clamp(n, 0, int(photo::stamps.size()) - 1);
            } else if (word == "sym") {
                sym_ = pb::Sym(std::clamp(n, 0, int(pb::Sym::Count) - 1));
            } else if (word == "zoom") {
                set_zoom(n, view_area.x + view_area.w / 2.0, view_area.y + view_area.h / 2.0);
            } else if (word == "undo") {
                do_undo();
            } else if (word == "redo") {
                do_redo();
            } else if (word == "effect") {
                fx_sel_ = std::clamp(n, 0, pb::effect_count - 1);
                apply_effect();
            } else if (word == "flip") {
                flip_picture();
            } else if (word == "clear") {
                clear_picture();
            } else if (word == "new") {
                save_now();
                new_seed_ = 4242;
                new_sel_ = std::clamp(n, 0, int(pb::Paper::Count) - 1);
                create_sheet();
            } else if (word == "album") {
                save_to_album();
                finish_job();
                tick_job();
            } else if (word == "gallery") {
                open_gallery();
            } else if (word == "photos") {
                open_photos();
            } else if (word == "effects") {
                open_effects();
            } else if (word == "papers") {
                open_new();
            } else if (word == "menu") {
                open_menu(true);
            } else if (word == "open") {
                save_now();
                open_drawing(rest);
            } else if (word == "sounds") {
                sounds_on_ = n != 0;
            } else if (word == "save") {
                save_now();
            }
        }
        refresh();
    }

    void set_tool_quiet(Tool t) {
        if (t == Tool::Picker && tool_ != Tool::Picker) {
            tool_before_pick_ = tool_;
        }
        tool_ = t;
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

    // A key badge that reads on any fill: on an accent button it gets a light ring.
    void badge(Canvas& c, int x, int cy, const std::string& key, bool on_accent) const {
        if (on_accent) {
            play::disc(c, x + 12, cy, 14, look().on_accent);
        }
        kit::key_badge(c, look(), font(), x, cy, key);
    }

    void text_button(Canvas& c, const Box& b, const std::string& label, bool accent, bool pressed, bool focus = false,
                     const std::string& key = "") const {
        const auto& l = look();
        const Rgb fill = accent ? l.accent : l.panel;
        button(c, b, fill, pressed, focus);
        const Rgb ink = accent ? l.on_accent : l.ink;
        const int dy = pressed ? 2 : 0;
        const std::string s = tr(label);
        const int room = b.w - 20 - (key.empty() ? 0 : 34);
        const int size = font().measure(s, 20) > room ? 16 : 20;
        const std::string fit = font().fit(s, size, room);
        if (key.empty()) {
            kit::text(c, font(), b.x + b.w / 2, font().centred(size, b.y + b.h / 2 + dy), fit, size, ink, 0);
        } else {
            const int w = font().measure(fit, size) + 34;
            const int x = b.x + (b.w - w) / 2;
            badge(c, x, b.y + b.h / 2 + dy, key, accent);
            kit::text(c, font(), x + 34, font().centred(size, b.y + b.h / 2 + dy), fit, size, ink);
        }
    }

    // A small picture (thumb size, 160x120) into `b`, with a thin rim.
    void picture_tile(Canvas& c, const Box& b, const pb::Pixels& px, int pw = pb::thumb_w, int ph = pb::thumb_h) const {
        const auto& l = look();
        if (px.size() != size_t(pw) * size_t(ph)) {
            c.rounded_rect(b.x, b.y, b.w, b.h, 4, l.panel);
            return;
        }
        // blit_view reads a 640x480 picture; a thumbnail is drawn by scaling it as one.
        const double zoom = std::min(double(b.w) / pw, double(b.h) / ph);
        thumb_blit(c, b, px, pw, ph, zoom);
        const Rgb rim = l.dark ? Rgb{0, 0, 0} : Rgb{60, 50, 40};
        c.fill_rect(b.x, b.y, b.w, 1, rim, 90);
        c.fill_rect(b.x, b.y + b.h - 1, b.w, 1, rim, 90);
        c.fill_rect(b.x, b.y, 1, b.h, rim, 90);
        c.fill_rect(b.x + b.w - 1, b.y, 1, b.h, rim, 90);
    }

    static void thumb_blit(Canvas& c, const Box& b, const pb::Pixels& px, int pw, int ph, double zoom) {
        const double k = c.scale(), ratio = zoom * k;
        const int X0 = std::max(0, c.to_px(b.x)), Y0 = std::max(0, c.to_px(b.y));
        const int X1 = std::min(c.pixel_w(), c.to_px(b.x + b.w)), Y1 = std::min(c.pixel_h(), c.to_px(b.y + b.h));
        for (int Y = Y0; Y < Y1; Y++) {
            const int sy = std::clamp(int((Y - b.y * k + .5) / ratio), 0, ph - 1);
            uint32_t* row = c.data() + size_t(Y) * size_t(c.pixel_w());
            for (int X = X0; X < X1; X++) {
                const int sx = std::clamp(int((X - b.x * k + .5) / ratio), 0, pw - 1);
                row[X] = px[size_t(sy) * size_t(pw) + size_t(sx)];
            }
        }
    }

    // The selection ring around a tile.
    void ring_around(Canvas& c, const Box& b) const {
        const auto& l = look();
        c.rounded_rect(b.x - 5, b.y - 5, b.w + 10, b.h + 10, 9, l.accent);
        c.rounded_rect(b.x - 2, b.y - 2, b.w + 4, b.h + 4, 6, l.background);
    }

    void header(Canvas& c, const std::string& title, const std::string& apply) const {
        const auto& l = look();
        text_button(c, back_button, "Back", false, pressed_ == WBack, false, "B");
        kit::text(c, font(), 320, font().centred(24, 26), font().fit(tr(title), 24, 340), 24, l.ink, 0);
        if (!apply.empty()) {
            text_button(c, apply_button, apply, true, pressed_ == WApply, false, "A");
        }
    }

    // A dark pill with text, readable over any picture (the top panel's labels).
    void label_pill(Canvas& c, int cx, int cy, const std::string& s, int size = 20, int alpha = 255) const {
        const int w = font().measure(s, size) + 36, h = size + 18;
        c.rounded_rect(cx - w / 2, cy - h / 2, w, h, h / 2, Rgb{18, 20, 28}, 190 * alpha / 255);
        kit::text(c, font(), cx, font().centred(size, cy), s, size, Rgb{250, 250, 252}, 0, alpha);
    }

    // The key hints along the top panel's foot, on a band so they read over the picture.
    void hints_band(Canvas& c, int alpha) const {
        if (alpha <= 0) {
            return;
        }
        const auto& l = look();
        Canvas band;
        band.resize_like(c, 640, 40);
        band.fill(l.background);
        kit::key_hints(band, l, font(), 320, 20, hints(), 0, 16);
        const int y0 = c.to_px(440);
        for (int y = 0; y < band.pixel_h() && y0 + y < c.pixel_h(); y++) {
            for (int x = 0; x < band.pixel_w() && x < c.pixel_w(); x++) {
                c.put_px(x, y0 + y, Rgb::from_px(band.at(x, y)), alpha * 225 / 255);
            }
        }
    }

    std::vector<kit::Hint> hints() const {
        switch (mode_) {
        case Mode::Draw:
            if (zoom_ > 0) {
                // Zoomed in the D-pad moves the view; L R and START (paints and Menu are on screen) give way.
                return {{"B", tr("Undo")}, {"Y", tr("Tool")}, {"LEFT RIGHT", tr("Move")}, {"SELECT", tr("Zoom")}};
            }
            // Redo has its button on the rail; the band keeps room for longer words (German, Russian).
            return {{"A", tr("Save to Album")},
                    {"B", tr("Undo")},
                    {"Y", tr("Tool")},
                    {"L R", tr("Colour")},
                    {"START", tr("Menu")}};
        case Mode::Menu:
            return {{"A", tr("Choose")}, {"B", tr("Back")}};
        case Mode::Effects:
            return {{"A", tr("Use it")}, {"B", tr("Back")}};
        case Mode::Gallery:
            return {{"A", tr("Open")}, {"X", tr("New")}, {"Y", tr("Delete")}, {"B", tr("Back")}};
        case Mode::Photos:
            if (ph_stacked_) {
                return {{"A", tr("Paint on it")},
                        {"Y", tr(ph_lower_ ? "Upper screen" : "Lower screen")},
                        {"B", tr("Back")}};
            }
            return {{"A", tr("Paint on it")}, {"B", tr("Back")}};
        case Mode::NewSheet:
            if (new_sel_ >= int(pb::Paper::Mandala)) {
                return {{"A", tr("Start")}, {"Y", tr("Another one")}, {"B", tr("Back")}};
            }
            return {{"A", tr("Start")}, {"B", tr("Back")}};
        case Mode::Confirm:
            return {{"A", tr("Delete")}, {"B", tr("Keep")}};
        }
        return {};
    }

    void draw_sparks(Canvas& c, bool easel) const;
    void draw_wall(Canvas& c);
    void build_desk(Canvas& c) const;
    void draw_desk(Canvas& c);
    void draw_rail_button(Canvas& c, int i) const;
    void draw_options(Canvas& c) const;
    void draw_easel_overlays(Canvas& c) const;
    void draw_menu(Canvas& c) const;
    void draw_effects(Canvas& c) const;
    void draw_grid(Canvas& c, const std::string& title, int count, const kit::Scroller& list, int sel,
                   bool gallery) const;
    void draw_papers(Canvas& c) const;
    void draw_confirm(Canvas& c) const;
    void draw_preview(Canvas& c, const pb::Pixels& px) const;
};

// ---- the top panel: the gallery wall ------------------------------------------------------------------------------

void Paintbox::draw_preview(Canvas& c, const pb::Pixels& px) const {
    if (px.size() == size_t(pb::N)) {
        pb::blit_view(c, {0, 0, 640, 480}, px, 0, 0, 1);
    } else {
        c.fill(look().background);
    }
}

void Paintbox::draw_top(Canvas& c) {
    const auto& l = look();
    scale_ = c.scale();
    switch (mode_) {
    case Mode::Draw:
    case Mode::Menu:
        draw_wall(c);
        break;
    case Mode::Effects:
        draw_preview(c, fx_preview_);
        label_pill(c, 320, 36, tr(pb::effect_names[size_t(fx_sel_)]), 24);
        hints_band(c, 255);
        break;
    case Mode::Gallery:
    case Mode::Confirm: {
        if (gal_sel_ == 0) {
            c.fill(l.background);
            play::backdrop(c, l);
            label_pill(c, 320, 220, tr("Start a new drawing"), 28);
        } else {
            draw_preview(c, gal_preview_);
            const auto& d = drawings_[size_t(gal_sel_ - 1)];
            label_pill(c, 320, 36,
                       fill(tr("{0} of {1}"), {std::to_string(gal_sel_), std::to_string(drawings_.size())}) + "  ·  " +
                           date_of(d.modified, l.twelve_hour),
                       20);
        }
        hints_band(c, 255);
        break;
    }
    case Mode::Photos:
        if (photos_.empty()) {
            c.fill(l.background);
            play::backdrop(c, l);
            label_pill(c, 320, 200, tr("No photos in the Album yet"), 24);
            kit::text(c, font(), 320, 260, tr("Take one with Menu + R in a game"), 20, l.muted, 0);
        } else {
            draw_preview(c, ph_preview_);
            label_pill(c, 320, 36, font().fit(photos_[size_t(ph_sel_)].title, 20, 520), 20);
        }
        hints_band(c, 255);
        break;
    case Mode::NewSheet:
        draw_preview(c, new_preview_);
        label_pill(c, 320, 36, tr(pb::paper_names[size_t(new_sel_)]), 24);
        hints_band(c, 255);
        break;
    }
}

// The picture at its own size, kept in wall_ and repainted only where it changed; the easel's window on it when
// zoomed in; sparkles; the tool in hand and the keys while the hand is still.
void Paintbox::draw_wall(Canvas& c) {
    const auto& l = look();
    const Key key{c.scale(), l.dark, l.accent.px()};
    if (wall_stale_ || key != wall_key_ || wall_.pixel_w() != c.pixel_w() || wall_.pixel_h() != c.pixel_h()) {
        wall_.resize_like(c, c.w(), c.h());
        pb::blit_view(wall_, {0, 0, 640, 480}, pic_, 0, 0, 1);
        wall_key_ = key;
        wall_stale_ = false;
    } else if (!wall_dirty_.empty()) {
        pb::Clip clip;
        clip.x0 = int(std::floor(wall_dirty_.x0 * c.scale())) - 1;
        clip.y0 = int(std::floor(wall_dirty_.y0 * c.scale())) - 1;
        clip.x1 = int(std::ceil(wall_dirty_.x1 * c.scale())) + 1;
        clip.y1 = int(std::ceil(wall_dirty_.y1 * c.scale())) + 1;
        pb::blit_view(wall_, {0, 0, 640, 480}, pic_, 0, 0, 1, clip);
    }
    wall_dirty_ = {};
    c.paste(wall_, 0, 0);
    // Where the easel is, when it shows only part.
    if (zoom_ > 0) {
        const int x = int(std::lround(pan_x_)), y = int(std::lround(pan_y_));
        const int w = int(std::lround(view_area.w / zoom())), h = int(std::lround(view_area.h / zoom()));
        c.fill_rect(0, 0, 640, y, Rgb{0, 0, 0}, 70);
        c.fill_rect(0, y + h, 640, 480 - y - h, Rgb{0, 0, 0}, 70);
        c.fill_rect(0, y, x, h, Rgb{0, 0, 0}, 70);
        c.fill_rect(x + w, y, 640 - x - w, h, Rgb{0, 0, 0}, 70);
        for (int k = 0; k < 2; k++) {
            const Rgb ink = k ? l.accent : Rgb{255, 255, 255};
            const int o = k ? 0 : 1;
            c.fill_rect(x - 2 + o, y - 2 + o, w + 4 - 2 * o, 2, ink);
            c.fill_rect(x - 2 + o, y + h - o, w + 4 - 2 * o, 2, ink);
            c.fill_rect(x - 2 + o, y - 2 + o, 2, h + 4 - 2 * o, ink);
            c.fill_rect(x + w - o, y - 2 + o, 2, h + 4 - 2 * o, ink);
        }
    }
    draw_sparks(c, false);
    if (pop_age_ >= 0) {
        const double t = std::clamp(pop_age_ / .26, 0.0, 1.0);
        const double grow = 1 + .7 * (1 - kit::ease_out(t));
        pb::draw_stamp(c, pop_stamp_, pop_x_, pop_y_, pop_scale_ * grow, int(255 * (1 - t)));
    }
    // The tool in hand, and the keys, while nothing is being drawn.
    const int a = hud_alpha();
    if (a > 0) {
        std::string what = tr(tool_names[int(tool_)]);
        if (tool_ != Tool::Eraser && tool_ != Tool::Stamps && tool_ != Tool::Picker) {
            what += "  ·  " + tr(pb::slot_names[size_t(ink_)]);
        }
        if (sym_ != pb::Sym::Off) {
            what += "  ·  " + tr(pb::sym_names[size_t(sym_)]);
        }
        if (zoom_ > 0) {
            what += "  ·  " + std::to_string(int(std::lround(zoom() * 100))) + "%";
        }
        const int size = 16, w = font().measure(what, size) + 56, h = 34;
        c.rounded_rect(12, 12, w, h, h / 2, Rgb{18, 20, 28}, 190 * a / 255);
        if (tool_ == Tool::Stamps) {
            pb::draw_stamp(c, stamp_, 30, 29, 1.4, a);
        } else {
            play::disc(c, 30, 29, 9, Rgb{255, 255, 255}, a);
            play::disc(c, 30, 29, 7, tool_ == Tool::Eraser ? rgb(pb::paper_colour(paper_)) : swatch_colour(ink_), a);
        }
        kit::text(c, font(), 48, font().centred(size, 29), what, size, Rgb{250, 250, 252}, -1, a);
        hints_band(c, a);
    }
}

void Paintbox::draw_sparks(Canvas& c, bool easel) const {
    for (const auto& s : sparks_) {
        if (s.age < 0) {
            continue;
        }
        const double fade = 1 - s.age / s.life;
        double x = s.x, y = s.y, size = s.size;
        if (easel) {
            x = lay_x(s.x), y = lay_y(s.y), size *= std::max(1.0, zoom() * .8);
            if (!view_area.contains(int(x), int(y))) {
                continue;
            }
        }
        const int a = int(255 * std::clamp(fade * 1.4, 0.0, 1.0));
        const Rgb col = rgb(s.colour);
        if (s.twinkle) {
            const int r = std::max(2, int(size * 2 * (.6 + .4 * std::sin(s.age * 20))));
            c.fill_rect(int(x) - r, int(y), 2 * r + 1, 1, col, a);
            c.fill_rect(int(x), int(y) - r, 1, 2 * r + 1, col, a);
            play::disc(c, int(x), int(y), std::max(1, r / 3), Rgb{255, 255, 255}, a);
        } else {
            play::disc(c, int(x), int(y), std::max(1, int(size * (.5 + .5 * fade))), col, a);
        }
    }
}

// Confetti over both panels and the hinge.
void Paintbox::draw_stage(Canvas& c, Screen, int top) {
    for (const auto& k : confetti_) {
        const int y = int(k.y) - top;
        if (y < -12 || y > 492) {
            continue;
        }
        const double flip = std::abs(std::cos(k.age * k.spin + k.phase));
        const int w = std::max(1, int(10 * flip)), h = 6;
        const int a = int(255 * std::clamp((k.life - k.age) / .4, 0.0, 1.0));
        c.rounded_rect(int(k.x) - w / 2, y - h / 2, w, h, 1, rgb(k.colour), a);
    }
}

// ---- the bottom panel: the easel -------------------------------------------------------------------------------

void Paintbox::draw_bottom(Canvas& c) {
    scale_ = c.scale();
    switch (mode_) {
    case Mode::Draw:
        draw_desk(c);
        draw_easel_overlays(c);
        break;
    case Mode::Menu:
        draw_desk(c);
        draw_easel_overlays(c);
        draw_menu(c);
        break;
    case Mode::Effects:
        play::backdrop(c, look());
        draw_effects(c);
        break;
    case Mode::Gallery:
        play::backdrop(c, look());
        draw_grid(c, "My drawings", int(drawings_.size()) + 1, gal_list_, gal_sel_, true);
        break;
    case Mode::Confirm:
        play::backdrop(c, look());
        draw_grid(c, "My drawings", int(drawings_.size()) + 1, gal_list_, gal_sel_, true);
        draw_confirm(c);
        break;
    case Mode::Photos:
        play::backdrop(c, look());
        draw_grid(c, "Paint on a photo", int(photos_.size()), ph_list_, ph_sel_, false);
        break;
    case Mode::NewSheet:
        play::backdrop(c, look());
        draw_papers(c);
        break;
    }
}

// The easel: drawn whole into desk_ when anything but the picture changed, else only the part of the picture that
// did; then copied to the panel.
void Paintbox::draw_desk(Canvas& c) {
    const auto& l = look();
    const Key key{c.scale(), l.dark, l.accent.px()};
    if (desk_stale_ || key != desk_key_ || desk_.pixel_w() != c.pixel_w() || desk_.pixel_h() != c.pixel_h()) {
        desk_.resize_like(c, c.w(), c.h());
        build_desk(desk_);
        desk_key_ = key;
        desk_stale_ = false;
    } else if (!desk_dirty_.empty()) {
        const double k = c.scale();
        pb::Clip clip;
        clip.x0 = int(std::floor(lay_x(desk_dirty_.x0) * k)) - 1;
        clip.y0 = int(std::floor(lay_y(desk_dirty_.y0) * k)) - 1;
        clip.x1 = int(std::ceil(lay_x(desk_dirty_.x1) * k)) + 1;
        clip.y1 = int(std::ceil(lay_y(desk_dirty_.y1) * k)) + 1;
        pb::blit_view(desk_, view_area, pic_, pan_x_, pan_y_, zoom(), clip);
    }
    desk_dirty_ = {};
    c.paste(desk_, 0, 0);
}

void Paintbox::build_desk(Canvas& c) const {
    const auto& l = look();
    play::backdrop(c, l);
    const Box v = view_area;
    play::soft_round(c, v.x - 2, v.y + 4, v.w + 4, v.h + 4, 6, l.shadow(), l.dark ? 110 : 40);
    pb::blit_view(c, v, pic_, pan_x_, pan_y_, zoom());
    play::touch_target(v);
    for (int i = 0; i < rail_buttons; i++) {
        draw_rail_button(c, i);
    }
    draw_options(c);
    // The paints (or, with stamps in hand, the stamps).
    if (tool_ == Tool::Stamps) {
        for (int i = 0; i < int(photo::stamps.size()); i++) {
            const Box b = stamp_box(i);
            const bool on = i == stamp_;
            button(c, b, on ? l.focus : l.panel, pressed_ == WSwatch0 + i, on);
            pb::draw_stamp(c, i, b.x + b.w / 2.0, b.y + b.h / 2.0 + (pressed_ == WSwatch0 + i ? 2 : 0), 3);
        }
        return;
    }
    for (int i = 0; i < pb::slot_count; i++) {
        const Box b = swatch_box(i);
        const bool on = i == ink_ && tool_ != Tool::Eraser;
        if (on) {
            c.rounded_rect(b.x - 4, b.y - 4, b.w + 8, b.h + 8, 15, l.accent);
            c.rounded_rect(b.x - 2, b.y - 2, b.w + 4, b.h + 4, 13, l.background);
        }
        const double press = pressed_ == WSwatch0 + i ? 1 : 0;
        if (i == pb::rainbow_slot) {
            // The rainbow: its bands.
            play::raised(c, l, b.x, b.y, b.w, b.h, 12, Rgb{255, 255, 255}, press);
            for (int y = b.y + 3; y < b.y + b.h - 3; y++) {
                const Rgb col = rgb(pb::rainbow((y - b.y) / double(b.h)));
                c.fill_rect(b.x + 4, y, b.w - 8, 1, col);
            }
            c.fill_rect(b.x + 4, b.y + 3, b.w - 8, (b.h - 6) / 3, Rgb{255, 255, 255}, 60);
        } else if (i == pb::picked_slot) {
            play::raised(c, l, b.x, b.y, b.w, b.h, 12, rgb(picked_), press);
            draw_glyph(c, Glyph::Picker, b.x + b.w / 2, b.y + b.h / 2, 16, play::Look::ink_on(rgb(picked_)),
                       rgb(picked_), 200);
        } else {
            play::raised(c, l, b.x, b.y, b.w, b.h, 12, rgb(pb::paints[size_t(i)]), press);
        }
        play::touch_target(b);
    }
}

void Paintbox::draw_rail_button(Canvas& c, int i) const {
    const auto& l = look();
    const Box b = rail_box(i);
    const bool on =
        (i < tool_count && i == int(tool_)) || (i == RMirror && sym_ != pb::Sym::Off) || (i == RZoom && zoom_ > 0);
    const Rgb fill = on ? l.accent : l.panel;
    const bool down = pressed_ == WRail0 + i;
    button(c, b, fill, down);
    Rgb ink = on ? l.on_accent : l.ink;
    const int cx = b.x + b.w / 2, cy = b.y + b.h / 2 + (down ? 2 : 0);
    const Rgb paint = tool_ == Tool::Eraser ? rgb(pb::paper_colour(paper_)) : swatch_colour(ink_);
    static const Glyph glyphs[rail_buttons] = {Glyph::Brush, Glyph::Spray,  Glyph::Bucket, Glyph::Shapes,
                                               Glyph::Stamp, Glyph::Eraser, Glyph::Picker, Glyph::Mirror,
                                               Glyph::Undo,  Glyph::Undo,   Glyph::Zoom,   Glyph::Menu};
    if ((i == RUndo && undo_.empty()) || (i == RRedo && redo_.empty())) {
        ink = play::mix(ink, fill, 150);
    }
    if (i == RZoom && zoom_ > 0) {
        const std::string z = std::to_string(int(std::lround(zoom() * 100))) + "%";
        kit::text(c, font(), cx, font().centred(20, cy), z, 20, ink, 0);
        return;
    }
    draw_glyph(c, glyphs[i], cx, cy, 28, ink, i == int(Tool::Stamps) ? Rgb{255, 212, 50} : paint, 255, i == RRedo);
    if (i == RMirror && sym_ != pb::Sym::Off) {
        static const char* ways[] = {"", "2", "4", "8"};
        play::disc(c, b.x + b.w - 12, b.y + 12, 10, l.on_accent);
        kit::text(c, font(), b.x + b.w - 12, font().centred(16, b.y + 12), ways[int(sym_)], 16, l.accent, 0);
    }
}

void Paintbox::draw_options(Canvas& c) const {
    const auto& l = look();
    const auto opts = options();
    if (opts.empty()) {
        // The picker: a word on what it does.
        const Box b{8, strip_y, 624, strip_h};
        c.rounded_rect(b.x, b.y, b.w, b.h, 14, l.panel, 160);
        kit::text(c, font(), 320, font().centred(20, b.y + b.h / 2), tr("Tap the picture to take its colour"), 20,
                  l.ink, 0);
        return;
    }
    const Rgb paint = swatch_colour(ink_);
    for (size_t i = 0; i < opts.size(); i++) {
        const auto& o = opts[i];
        const Box b = o.box;
        const bool on = option_on(o), down = pressed_ == WOpt0 + int(i);
        button(c, b, on ? l.focus : l.panel, down, on);
        const int cx = b.x + b.w / 2, cy = b.y + b.h / 2 + (down ? 2 : 0);
        switch (o.kind) {
        case 0: // a dot as big as the brush (in the easel's own scale)
        case 1:
        case 5: {
            const double r = o.kind == 0   ? brush_sizes[o.value]
                             : o.kind == 1 ? spray_sizes[o.value] / 2.4
                                           : line_sizes[o.value];
            const int pr = std::clamp(int(std::lround(r * (o.kind == 1 ? 1 : zooms[0] * 1.2))), 1, 18);
            const Rgb col = tool_ == Tool::Eraser ? l.muted : paint;
            if (o.kind == 1) {
                // Specks in a circle.
                for (int k = 0; k < 14; k++) {
                    const double a = k * 2.4, d = pr * std::sqrt((k % 7 + 1) / 7.0);
                    play::disc(c, int(cx + std::cos(a) * d), int(cy + std::sin(a) * d), 2, col);
                }
            } else {
                play::disc(c, cx, cy, std::max(3, int(pr)), col); // the smallest was a dot of one pixel
            }
            break;
        }
        case 2: { // a swatch of the pattern
            const Box s{b.x + 10, b.y + 8, b.w - 20, b.h - 16};
            const uint32_t ink = ink_ == pb::rainbow_slot ? pb::rainbow(0) : ink_colour();
            const uint32_t ground = pb::rgba(255, 255, 255);
            for (int y = 0; y < s.h; y++) {
                for (int x = 0; x < s.w; x++) {
                    const uint32_t v = pb::pattern_colour(pb::Pattern(o.value), ink, ground, x * 2, y * 2, 0, 0);
                    c.fill_rect(s.x + x, s.y + y, 1, 1,
                                rgb(o.value == int(pb::Pattern::Rainbow) ? pb::rainbow(x / double(s.w)) : v));
                }
            }
            break;
        }
        case 3: { // the shape
            const Rgb col = on ? l.ink : l.muted;
            const int s = 13;
            switch (pb::Shape(o.value)) {
            case pb::Shape::Line:
                kit::line(c, cx - s, cy + s * .5, cx + s, cy - s * .5, 3, col);
                break;
            case pb::Shape::Box:
                c.fill_rect(cx - s, cy - s + 3, 2 * s, 3, col), c.fill_rect(cx - s, cy + s - 6, 2 * s, 3, col);
                c.fill_rect(cx - s, cy - s + 3, 3, 2 * s - 6, col),
                    c.fill_rect(cx + s - 3, cy - s + 3, 3, 2 * s - 6, col);
                break;
            case pb::Shape::Ellipse:
                play::ring(c, cx, cy, s, 3, 1, col);
                break;
            case pb::Shape::Heart:
            case pb::Shape::Star: {
                const bool heart = pb::Shape(o.value) == pb::Shape::Heart;
                for (int y = -s; y <= s; y++) {
                    for (int x = -s; x <= s; x++) {
                        const double u = x / double(s), v = y / double(s);
                        if (heart ? photo::in_heart(u, v * 1.1 + .05) : pb::in_star(u, v)) {
                            c.fill_rect(cx + x, cy + y, 1, 1, heart ? Rgb{232, 56, 64} : Rgb{255, 212, 50});
                        }
                    }
                }
                break;
            }
            default:
                break;
            }
            break;
        }
        case 4: // filled or outline
            kit::text(c, font(), cx, font().centred(16, cy), tr(filled_ ? "Filled" : "Outline"), 16, l.ink, 0);
            break;
        default: { // a stamp's size
            const double cell = 1.4 + o.value * .9;
            pb::draw_stamp(c, stamp_, cx, cy, cell);
            break;
        }
        }
    }
}

// Over the easel, every frame: mirror guides, a stamp under the finger, sparkles, the colour under the dropper.
void Paintbox::draw_easel_overlays(Canvas& c) const {
    const auto& l = look();
    const Box v = view_area;
    if (sym_ != pb::Sym::Off) {
        const double gx = lay_x(pb::W / 2.0), gy = lay_y(pb::H / 2.0);
        auto dashes_v = [&](double x) {
            if (x < v.x || x >= v.x + v.w) {
                return;
            }
            for (int y = v.y; y < v.y + v.h; y += 12) {
                c.fill_rect(int(x), y, 1, 6, l.accent, 150);
            }
        };
        auto dashes_h = [&](double y) {
            if (y < v.y || y >= v.y + v.h) {
                return;
            }
            for (int x = v.x; x < v.x + v.w; x += 12) {
                c.fill_rect(x, int(y), 6, 1, l.accent, 150);
            }
        };
        dashes_v(gx);
        if (sym_ != pb::Sym::Mirror) {
            dashes_h(gy);
        }
    }
    if (ghost_ && tool_ == Tool::Stamps) {
        const double cell = pb::stamp_scales[size_t(stamp_size_)] * zoom();
        double xs[8], ys[8];
        for (int k = 0, n = sym_points(last_x_, last_y_, xs, ys); k < n; k++) {
            pb::draw_stamp(c, stamp_, lay_x(xs[k]), lay_y(ys[k]), cell, k ? 110 : 190);
        }
    }
    if (painting_ && tool_ == Tool::Picker) {
        // A loupe above the finger with the colour it would take.
        const int ix = std::clamp(int(last_x_), 0, pb::W - 1), iy = std::clamp(int(last_y_), 0, pb::H - 1);
        const Rgb col = rgb(pic_[size_t(iy) * pb::W + size_t(ix)]);
        const int x = int(lay_x(last_x_)), y = int(lay_y(last_y_)) - 52;
        play::disc(c, x, y, 26, Rgb{255, 255, 255});
        play::disc(c, x, y, 22, col);
        play::ring(c, x, y, 27, 2, 1, Rgb{30, 30, 36});
    }
    draw_sparks(c, true);
    if (pop_age_ >= 0) {
        const double t = std::clamp(pop_age_ / .26, 0.0, 1.0);
        const double grow = 1 + .7 * (1 - kit::ease_out(t));
        pb::draw_stamp(c, pop_stamp_, lay_x(pop_x_), lay_y(pop_y_), pop_scale_ * zoom() * grow, int(255 * (1 - t)));
    }
}

void Paintbox::draw_menu(Canvas& c) const {
    const auto& l = look();
    c.fill_rect(0, 0, 640, 480, l.shadow(), l.dark ? 150 : 90);
    const Box card{16, 40, 608, 420};
    play::soft_round(c, card.x, card.y + 6, card.w, card.h, 18, l.shadow(), l.dark ? 120 : 50);
    c.rounded_rect(card.x, card.y, card.w, card.h, 18, l.background);
    c.rounded_rect(card.x + 1, card.y + 1, card.w - 2, card.h - 2, 17, l.panel, 120);
    kit::text(c, font(), 40, font().centred(24, 70), tr("Paintbox"), 24, l.ink);
    const auto d = date_of(modified_, l.twelve_hour);
    kit::text(c, font(), 600, font().centred(16, 70), d, 16, l.muted, 1);
    for (int i = 0; i < menu_items; i++) {
        text_button(c, menu_item_box(i), menu_label(i), i == 2, pressed_ == WMenu0 + i,
                    menu_focus_shown_ && menu_focus_ == i);
    }
}

void Paintbox::draw_effects(Canvas& c) const {
    const auto& l = look();
    header(c, "Magic effects", "Use it");
    for (int i = 0; i < pb::effect_count; i++) {
        const Box t = effect_tile(i);
        const bool sel = i == fx_sel_;
        if (sel) {
            ring_around(c, t);
        }
        play::raised(c, l, t.x, t.y, t.w, t.h, 12, sel ? l.focus : l.panel, pressed_ == WTile0 + i ? 1 : 0);
        play::touch_target(t);
        const Box p{t.x + 28, t.y + 8, 144, 108};
        if (size_t(i) < fx_thumbs_.size() && !fx_thumbs_[size_t(i)].empty()) {
            picture_tile(c, p, fx_thumbs_[size_t(i)]);
        } else {
            c.rounded_rect(p.x, p.y, p.w, p.h, 4, l.background);
            play::ring(c, p.x + p.w / 2, p.y + p.h / 2, 12, 3, .7, l.muted);
        }
        kit::text(c, font(), t.x + t.w / 2, t.y + t.h - 4, font().fit(tr(pb::effect_names[size_t(i)]), 16, t.w - 12),
                  16, sel ? l.ink : l.muted, 0);
    }
}

void Paintbox::draw_grid(Canvas& c, const std::string& title, int count, const kit::Scroller& list, int sel,
                         bool gallery) const {
    const auto& l = look();
    kit::text(c, font(), 24, font().centred(24, 30), tr(title), 24, l.ink);
    kit::text(c, font(), 616, font().centred(16, 30), std::to_string(gallery ? count - 1 : count), 16, l.muted, 1);
    // The tiles, cut off above the action bar.
    Canvas area;
    area.resize_like(c, 640, grid_view);
    std::copy_n(c.data() + size_t(c.to_px(grid_top)) * size_t(c.pixel_w()), size_t(area.pixel_w()) * area.pixel_h(),
                area.data());
    const double scroll = list.offset();
    if (!gallery && count == 0) {
        kit::text(area, font(), 320, 150, tr("No photos in the Album yet"), 24, l.muted, 0);
    }
    for (int i = 0; i < count; i++) {
        Box b = grid_tile(i, scroll);
        b.y -= grid_top;
        if (b.y + b.h < -8 || b.y > area.h() + 8) {
            continue;
        }
        if (i == sel) {
            ring_around(area, b);
        }
        if (gallery && i == 0) {
            play::raised(area, l, b.x, b.y, b.w, b.h, 12, l.accent, pressed_ == WTile0 ? 1 : 0);
            draw_glyph(area, Glyph::Plus, b.x + b.w / 2, b.y + b.h / 2 - 14, 36, l.on_accent, l.on_accent);
            kit::text(area, font(), b.x + b.w / 2, b.y + b.h / 2 + 40, font().fit(tr("New drawing"), 20, b.w - 16), 20,
                      l.on_accent, 0);
            continue;
        }
        const pb::Pixels* px = nullptr;
        if (gallery) {
            const auto it = gal_thumbs_.find(drawings_[size_t(i - 1)].id);
            px = it == gal_thumbs_.end() ? nullptr : &it->second;
        } else {
            const auto it = ph_thumbs_.find(photos_[size_t(i)].path.string());
            px = it == ph_thumbs_.end() ? nullptr : &it->second;
        }
        play::soft_round(area, b.x - 1, b.y + 3, b.w + 2, b.h + 2, 6, l.shadow(), l.dark ? 110 : 40);
        if (px) {
            picture_tile(area, b, *px);
        } else {
            area.rounded_rect(b.x, b.y, b.w, b.h, 4, l.panel);
            play::ring(area, b.x + b.w / 2, b.y + b.h / 2, 12, 3, .7, l.muted);
        }
        if (gallery && drawings_[size_t(i - 1)].id == id_) {
            play::chip(area, l, font(), b.x + 8, b.y + b.h - 18, tr("Open"), true);
        }
    }
    // Soft edges where tiles scroll under, and a bar when the grid is longer than the view.
    if (scroll > 1) {
        for (int k = 0; k < 10; k++) {
            area.fill_rect(0, k, 640, 1, l.background, 200 - k * 20);
        }
    }
    if (scroll < list.max - 1) {
        for (int k = 0; k < 10; k++) {
            area.fill_rect(0, grid_view - 1 - k, 640, 1, l.background, 200 - k * 20);
        }
    }
    if (list.max > 0) {
        const double total = grid_view + list.max;
        const int bh = std::max(28, int(grid_view * grid_view / total));
        const double at = std::clamp(scroll / list.max, 0.0, 1.0);
        area.rounded_rect(633, 4 + int((grid_view - 8 - bh) * at), 3, bh, 1, l.muted, 160);
    }
    c.paste(area, 0, grid_top);
    if (gallery) {
        static const char* labels[] = {"New", "Delete", "Back", "Open"};
        static const char* keys[] = {"X", "Y", "B", "A"};
        for (int i = 0; i < 4; i++) {
            text_button(c, action_box(i, 4), labels[i], i == 3, pressed_ == WAction0 + i, false, keys[i]);
        }
    } else {
        text_button(c, action_box(0, 3), "Back", false, pressed_ == WAction0, false, "B");
        text_button(c, action_box(1, 3), ph_lower_ ? "Upper screen" : "Lower screen", false, pressed_ == WAction0 + 1,
                    false, ph_stacked_ ? "Y" : "");
        if (!ph_stacked_) {
            const Box b = action_box(1, 3);
            c.rounded_rect(b.x, b.y, b.w, b.h, 14, l.background, 150);
        }
        text_button(c, action_box(2, 3), "Paint on it", true, pressed_ == WAction0 + 2, false, "A");
    }
}

void Paintbox::draw_papers(Canvas& c) const {
    const auto& l = look();
    header(c, "New drawing", "Start");
    for (int i = 0; i < int(pb::Paper::Count); i++) {
        const Box t = paper_tile(i);
        const bool sel = i == new_sel_;
        if (sel) {
            ring_around(c, t);
        }
        play::raised(c, l, t.x, t.y, t.w, t.h, 12, sel ? l.focus : l.panel, pressed_ == WTile0 + i ? 1 : 0);
        play::touch_target(t);
        const Box p{t.x + 20, t.y + 10, 160, 120};
        if (size_t(i) < new_thumbs_.size() && !new_thumbs_[size_t(i)].empty()) {
            picture_tile(c, p, new_thumbs_[size_t(i)]);
        } else {
            c.rounded_rect(p.x, p.y, p.w, p.h, 4, l.background);
            play::ring(c, p.x + p.w / 2, p.y + p.h / 2, 12, 3, .7, l.muted);
        }
        kit::text(c, font(), t.x + t.w / 2, t.y + t.h - 10, font().fit(tr(pb::paper_names[size_t(i)]), 20, t.w - 12),
                  20, sel ? l.ink : l.muted, 0);
    }
}

void Paintbox::draw_confirm(Canvas& c) const {
    const auto& l = look();
    c.fill_rect(0, 0, 640, 480, l.shadow(), l.dark ? 160 : 100);
    const Box card{64, 96, 512, 296};
    play::soft_round(c, card.x, card.y + 6, card.w, card.h, 18, l.shadow(), l.dark ? 120 : 50);
    c.rounded_rect(card.x, card.y, card.w, card.h, 18, l.background);
    c.rounded_rect(card.x + 1, card.y + 1, card.w - 2, card.h - 2, 17, l.panel, 120);
    kit::text(c, font(), 320, 160, tr("Delete this drawing?"), 28, l.ink, 0);
    kit::text(c, font(), 320, 204, tr("It goes for good."), 20, l.muted, 0);
    kit::text(c, font(), 320, 234, tr("Copies in the Album stay."), 20, l.muted, 0);
    text_button(c, confirm_button(0), "Keep", false, pressed_ == WAction0, false, "B");
    const Box del = confirm_button(1);
    const Rgb red{214, 64, 69};
    play::raised(c, l, del.x, del.y, del.w, del.h, 14, red, pressed_ == WAction0 + 1 ? 1 : 0);
    play::touch_target(del);
    const int w = font().measure(tr("Delete"), 20) + 34, x = del.x + (del.w - w) / 2;
    badge(c, x, del.y + del.h / 2, "A", true);
    kit::text(c, font(), x + 34, font().centred(20, del.y + del.h / 2), tr("Delete"), 20, Rgb{255, 255, 255});
}

// ---- --dump -------------------------------------------------------------------------------------------------------

int dump() {
    const char* data = std::getenv("RGDS_APP_DATA");
    if (!data) {
        std::printf("RGDS_APP_DATA is not set\n");
        return 1;
    }
    pb::Gallery gal;
    gal.root = pb::fs::path(data) / "drawings";
    auto list = gal.list();
    std::sort(list.begin(), list.end(), [](const pb::Drawing& a, const pb::Drawing& b) { return a.id < b.id; });
    for (const auto& d : list) {
        pb::Pixels px;
        pb::Paper paper;
        if (!gal.load(d.id, px, paper)) {
            std::printf("drawing %s unreadable\n", d.id.c_str());
            continue;
        }
        const long painted = long(std::count_if(px.begin(), px.end(), [&](uint32_t v) {
            return (v & 0xFFFFFFu) != (pb::paper_colour(paper) & 0xFFFFFFu);
        }));
        std::printf("drawing %s paper=%d painted=%ld sum=%08x\n", d.id.c_str(), int(paper), painted, pb::checksum(px));
    }
    const auto album = pb::album_root(data) / "paintbox";
    int pictures = 0;
    std::error_code ec;
    for (const auto& e : pb::fs::directory_iterator(album, ec)) {
        pictures += e.path().extension() == ".png" ? 1 : 0;
    }
    std::printf("album=%d\n", pictures);
    kit::Store s;
    if (s.read((pb::fs::path(data) / "state.ini").string())) {
        std::printf("open=%s tool=%s ink=%s sym=%s\n", s.get("drawing").c_str(), s.get("tool").c_str(),
                    s.get("ink").c_str(), s.get("sym").c_str());
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; i++) {
        if (std::string(argv[i]) == "--dump") {
            return dump();
        }
    }
    Paintbox app;
    for (int i = 1; i < argc; i++) {
        if (std::string(argv[i]) == "--script" && i + 1 < argc) {
            app.script = argv[++i];
        }
    }
    kit::Options options;
    options.title = "Paintbox";
    options.id = "paintbox";
    return kit::run(app, options, argc, argv);
}
