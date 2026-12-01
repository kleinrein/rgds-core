// SPDX-License-Identifier: GPL-3.0-or-later
// Notes for RG DS Core: a notebook of handwritten and typed pages across both panels.
//
// The top panel is the page as a whole, with the notebook's other pages as a strip beside it and a frame showing
// where the writing window is. The bottom panel is that window, magnified twice: you write big with a finger and it
// lands small and neat on the page above. The window moves on like a line of text: when the writing nears its
// right edge it slides on after a short pause, A (or the return key) starts the next line, the D-pad (and the
// stick, and two fingers where the kit reports them) moves it anywhere. L and R turn the page: the page rises from
// the bottom panel through the hinge onto the top one (or drops back down), one motion.
//
//   notes                        the app (rgds-appkit; --frames/--shot/--press/--tap as the kit documents)
//   notes --dump                 no window: print the notebook in $RGDS_APP_DATA (pages, strokes, text)
#include "notebook.hpp"
#include "render.hpp"

#include "rgds/appkit.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace kit = rgds::appkit;
using kit::Box;
using kit::Button;
using kit::Canvas;
using kit::Rgb;
using kit::Screen;
using notes::Item;
using notes::Op;
using notes::Page;
using notes::Paper;
using notes::View;

namespace {

enum class Tool {
    Pen,
    Marker,
    Eraser,
    Text
};
constexpr int tool_count = 4;

// ---- layout (640 x 480 on each panel) ----------------------------------------------------------------------------
constexpr double zoom = 2.0;          // the writing window: bottom layout units per page unit
const Box page_box{16, 12, 544, 408}; // the whole page on the top panel (4:3, as the page)
constexpr double top_k = 544.0 / notes::page_w;
const Box strip_box{572, 12, 56, 408}; // the notebook's pages, beside it
constexpr int thumb_w = 56, thumb_h = 42, thumb_step = 52, strip_first = 44;
constexpr int top_hints_cy = 440, top_hints_cy2 = 464; // two rows of key hints under the page
const Box write_full{0, 0, 640, 396};                  // the writing window on the bottom panel
const Box tool_track{12, 414, 204, 56};                // pen, marker, eraser, text
constexpr int colour_x = 226, colour_w = 44;           // four ink swatches
const Box undo_box{410, 418, 50, 48}, redo_box{466, 418, 50, 48}, newline_box{522, 418, 50, 48},
    menu_box{578, 418, 50, 48};
const Box flip_low{96, 30, 448, 336}; // where a page sits on the bottom panel as it flips (4:3)
// The page sheet (START).
const Box sheet_box{24, 20, 592, 440};
// New page, Delete, Move earlier, Move later, Paper, Ink, then Export across the whole last row.
constexpr int menu_items = 7;

Box menu_item(int i) {
    if (i == menu_items - 1) {
        return {48, 96 + 3 * 74, 544, 64};
    }
    return {48 + (i % 2) * 280, 96 + (i / 2) * 74, 264, 64};
}

const Box sheet_close{536, 32, 64, 52};

std::string data_folder() {
    if (const char* d = std::getenv("RGDS_APP_DATA"); d && *d) {
        return d;
    }
    const char* home = std::getenv("HOME");
    return (fs::path(home ? home : ".") / ".rgds-apps" / "notes").string();
}

std::string place_name(const std::string& path);

class Notes : public kit::App {
public:
    std::string data;

    std::vector<Page> pages;
    int cur = 0, next_id = 1;
    Tool tool = Tool::Pen;
    int colour = 0;

    void load(const kit::Store& s) override {
        pages.clear();
        for (const auto& id : s.list("pages")) {
            std::string body;
            Page p;
            p.id = id;
            if (!notes::read_file(page_path(id), body)) {
                std::fprintf(stderr, "notes: page %s has no file (%s), left out\n", id.c_str(), page_path(id).c_str());
                continue;
            }
            if (!notes::parse(body, p)) {
                // Not a page this app can read: set aside beside the others (never overwritten), not lost.
                std::error_code ec;
                std::string aside = page_path(id) + ".bad";
                for (int n = 2; fs::exists(aside, ec); n++) {
                    aside = page_path(id) + "." + std::to_string(n) + ".bad";
                }
                fs::rename(page_path(id), aside, ec);
                std::fprintf(stderr, "notes: page %s could not be read, kept as %s\n", id.c_str(), aside.c_str());
                set_aside_ = fs::path(aside).filename().string();
                continue;
            }
            pages.push_back(std::move(p));
        }
        next_id = int(std::max(1L, s.integer("next_id", 1)));
        for (const auto& p : pages) {
            if (p.id.size() > 1) {
                next_id = std::max(next_id, std::atoi(p.id.c_str() + 1) + 1);
            }
        }
        if (pages.empty()) {
            pages.push_back(new_page(Paper(std::clamp(s.integer("paper", 0), 0L, 2L))));
        }
        cur = int(std::clamp(s.integer("page", 0), 0L, long(pages.size()) - 1));
        tool = Tool(std::clamp(s.integer("tool", 0), 0L, 2L)); // never start in text
        colour = int(std::clamp(s.integer("colour", 0), 0L, long(notes::colours - 1)));
        auto& p = pages[size_t(cur)];
        if (s.has("wx")) {
            p.wx = s.number("wx"), p.wy = s.number("wy");
        }
        enter_page(false);
    }

    void save(kit::Store& s) const override {
        fs::create_directories(fs::path(data) / "pages");
        std::vector<std::string> ids;
        for (const auto& p : pages) {
            ids.push_back(p.id);
            if (p.dirty && notes::write_atomic(page_path(p.id), notes::serialise(p))) {
                p.dirty = false;
            }
        }
        for (const auto& id : dropped_) {
            std::error_code ec;
            fs::remove(page_path(id), ec);
        }
        dropped_.clear();
        s.set_list("pages", ids);
        s.set("page", cur);
        s.set("next_id", next_id);
        s.set("tool", int(tool == Tool::Text ? Tool::Pen : tool));
        s.set("colour", colour);
        s.set("paper", int(pages[size_t(cur)].paper));
        // While typing the window is the short one above the keys: keep where it was before they came up.
        s.set("wx", keyboard_open_ ? saved_wx_ : twx_);
        s.set("wy", keyboard_open_ ? saved_wy_ : twy_);
    }

    void update(const kit::Input& real, double dt) override;
    void draw_top(Canvas& c) override;
    void draw_bottom(Canvas& c) override;

private:
    // ---- the writing window (page units) ---------------------------------------------------------------------
    double wx_ = 0, wy_ = 0, twx_ = 0, twy_ = 0;

    Box write_box() const { return keyboard_open_ ? Box{0, 0, 640, kb_.bounds().y - 4} : write_full; }

    double ww() const { return write_box().w / zoom; }

    double wh() const { return write_box().h / zoom; }

    // The window's y with this baseline two thirds down (room above for capitals, below for descenders).
    double line_wy(double baseline) const { return baseline - .66 * wh(); }

    int baseline_now() const { return notes::snap_baseline(twy_ + .66 * wh()); }

    double clamp_x(double x) const { return std::clamp(x, 0.0, notes::page_w - ww()); }

    double clamp_y(double y) const { return std::clamp(y, 0.0, notes::page_h - wh()); }

    View bottom_view() const {
        View v;
        v.ox = wx_, v.oy = wy_, v.k = zoom, v.dx = write_box().x, v.dy = write_box().y;
        return v;
    }

    View top_view() const {
        View v;
        v.k = top_k, v.dx = page_box.x, v.dy = page_box.y;
        return v;
    }

    void move_window(double x, double y, bool instant = false) {
        twx_ = clamp_x(x), twy_ = clamp_y(y);
        if (instant || !animations()) {
            wx_ = twx_, wy_ = twy_;
        }
        auto& p = pages[size_t(cur)];
        p.wx = twx_, p.wy = twy_;
        save_soon();
        redraw();
    }

    void next_line() {
        const int b = baseline_now() + notes::line_gap;
        if (b > notes::last_line) {
            haptic(Haptic::Edge);
            toast(tr_("The last line: R turns to a new page"), 0);
            return;
        }
        haptic(Haptic::Tick);
        move_window(notes::margin_x - 40, line_wy(b));
    }

    // ---- pages -----------------------------------------------------------------------------------------------
    std::string page_path(const std::string& id) const { return (fs::path(data) / "pages" / (id + ".txt")).string(); }

    Page new_page(Paper paper) {
        Page p;
        p.id = "p" + std::to_string(next_id++);
        p.paper = paper;
        p.dirty = true;
        return p;
    }

    Page& page() { return pages[size_t(cur)]; }

    const Page& page() const { return pages[size_t(cur)]; }

    // The window where it was on this page, or at the first line.
    void enter_page(bool animate_it) {
        auto& p = page();
        const double x = p.wx >= 0 ? p.wx : notes::margin_x - 40;
        const double y = p.wy >= 0 ? p.wy : line_wy(notes::first_line);
        twx_ = clamp_x(x), twy_ = clamp_y(y);
        if (!animate_it) {
            wx_ = twx_, wy_ = twy_;
        }
        erase_hidden_.clear();
        gen_++;
    }

    void flip(int dir);
    void land_flip();

    // ---- editing ---------------------------------------------------------------------------------------------
    int gen_ = 0; // bumped on anything that changes how the page looks (caches key on it)
    Item stroke_;
    bool drawing_ = false, erasing_ = false, panning_ = false;
    std::vector<bool> erase_hidden_;
    double erase_x_ = -1, erase_y_ = -1;
    double last_x_ = 0, last_y_ = 0, last_w_ = 0;
    uint32_t last_ms_ = 0;
    uint32_t advance_at_ = 0;
    double pan_x_ = 0, pan_y_ = 0;

    void commit(Op op) {
        page().commit(std::move(op));
        gen_++;
        save_soon();
        redraw();
    }

    void undo(bool back) {
        if (back ? page().step_back() : page().step_forward()) {
            haptic(Haptic::Back);
            gen_++;
            save_soon();
            redraw();
        } else {
            haptic(Haptic::Edge);
        }
    }

    void set_tool(Tool t) {
        if (t == tool) {
            return;
        }
        tool = t;
        haptic(Haptic::Select);
        save_soon();
        redraw();
    }

    void pen_down(double x, double y, uint32_t ms);
    void pen_move(double x, double y, uint32_t ms);
    void pen_up();
    void erase_at(double x, double y);
    void erase_end();
    void writing_touch(const kit::Input& in);
    void maybe_advance();
    void toolbar_tap(int x, int y);

    // ---- typing ----------------------------------------------------------------------------------------------
    kit::Keyboard kb_;
    bool keyboard_open_ = false;
    int edit_index_ = -1;   // the text block being typed (in the page's items while typing)
    bool edit_new_ = false; // it was not on the page before
    Item edit_before_;
    double saved_wx_ = 0, saved_wy_ = 0; // the window before the keys came up
    std::string prev_text_;              // the text and cursor before this step's key (undone when there's no room)
    int prev_cursor_ = 0;
    void type_here();
    bool wrap_line();
    void open_text(int index, double x, double baseline);
    void close_text(bool keep);
    void typing_input(const kit::Input& in);
    void follow_caret();

    std::string& edit_text() { return page().items[size_t(edit_index_)].text; }

    // ---- the page sheet --------------------------------------------------------------------------------------
    bool menu_ = false, delete_armed_ = false;
    int menu_focus_ = 0;
    std::string last_export_;
    std::string set_aside_; // a page file that could not be read, set aside at load (said once)
    void menu_input(const kit::Input& in);
    void menu_action(int i);
    std::string export_page();

    // ---- motion ----------------------------------------------------------------------------------------------
    bool flipping_ = false;
    int flip_dir_ = 0;
    uint32_t flip_t0_ = 0;
    static constexpr double flip_seconds = .5;
    double tool_anim_ = 0;
    double press_[4] = {}; // undo, redo, new line, menu
    bool show_focus_ = false;

    // ---- caches ----------------------------------------------------------------------------------------------
    notes::TextPainter text_;
    Canvas top_layer_, old_layer_, fly_layer_, view_layer_;
    int top_gen_ = -1, view_gen_ = -1;
    bool top_dark_ = false, view_dark_ = false;
    double view_x_ = -1, view_y_ = -1;
    Box view_box_{};

    struct Thumb {
        int version = -1;
        bool dark = false;
        Canvas c;
    };

    std::map<std::string, Thumb> thumbs_;
    mutable std::vector<std::string> dropped_; // page files to remove at the next save

    std::string tr_(const std::string& s) const { return tr(s); }

    // A translated template with {0} and {1} filled in.
    std::string tr_(const std::string& s, const std::string& a, const std::string& b = "") const {
        std::string out = tr(s);
        for (const auto& [key, value] : {std::pair<std::string, std::string>{"{0}", a}, {"{1}", b}}) {
            if (const size_t at = out.find(key); at != std::string::npos) {
                out.replace(at, key.size(), value);
            }
        }
        return out;
    }

    notes::RenderOptions render_options() const {
        notes::RenderOptions o;
        o.dark = look().dark;
        o.hidden = erase_hidden_.empty() ? nullptr : &erase_hidden_;
        o.caret_item = keyboard_open_ ? edit_index_ : -1;
        o.caret_on = keyboard_open_;
        o.caret_byte = kb_.cursor;
        return o;
    }

    void render_page(Canvas& layer, const Page& p, const View& v, const notes::RenderOptions& o) {
        const Box all{0, 0, layer.w(), layer.h()};
        notes::draw_paper(layer, p.paper, notes::inks(o.dark), v, all);
        notes::draw_items(layer, font(), text_, p, v, o, all);
    }

    const Canvas& top_page(Canvas& like);
    const Canvas& thumb(Canvas& like, const Page& p);
    void draw_live(Canvas& c, const View& v);
    void draw_toolbar(Canvas& c);
    void draw_sheet(Canvas& c);
    void draw_glyph(Canvas& c, int which, int cx, int cy, Rgb ink) const;
};

// ---------------------------------------------------------------------------------------------------------------
// Input.

void Notes::update(const kit::Input& real, double dt) {
    const kit::Input& in = real;
    if (flipping_) { // the page is turning: input waits
        animate();
        redraw(Screen::Top);
        return;
    }
    if (in.buttons_used) {
        show_focus_ = true;
    }
    if (in.touch.began) {
        show_focus_ = false;
    }

    if (!set_aside_.empty()) {
        toast(tr_("A page could not be read; its file was kept as {0}", set_aside_), 2);
        set_aside_.clear();
    }
    if (menu_) {
        menu_input(in);
    } else if (keyboard_open_) {
        typing_input(in);
    } else {
        if (in.pressed(Button::L)) {
            flip(-1);
        } else if (in.pressed(Button::R)) {
            flip(1);
        }
        if (flipping_) {
            return;
        }
        if (in.pressed(Button::B)) {
            press_[0] = 1, undo(true);
        }
        if (in.pressed(Button::X)) {
            press_[1] = 1, undo(false);
        }
        if (in.pressed(Button::Y)) {
            set_tool(Tool((int(tool) + 1) % 3));
        }
        if (in.pressed(Button::A)) {
            press_[2] = 1, next_line();
        }
        if (in.pressed(Button::Left)) {
            move_window(twx_ - ww() / 3, twy_);
        }
        if (in.pressed(Button::Right)) {
            move_window(twx_ + ww() / 3, twy_);
        }
        if (in.pressed(Button::Up)) {
            move_window(twx_, line_wy(baseline_now() - notes::line_gap));
        }
        if (in.pressed(Button::Down)) {
            move_window(twx_, line_wy(baseline_now() + notes::line_gap));
        }
        if (in.pressed(Button::Start)) {
            press_[3] = 1;
            menu_ = true, delete_armed_ = false, menu_focus_ = 0;
            haptic(Haptic::Select);
            redraw();
        }
        if (in.pressed(Button::Select)) {
            type_here();
        }
        if (!menu_ && !keyboard_open_) {
            writing_touch(in);
        }
        maybe_advance();
    }

    // Motion.
    bool top = false, bottom = false;
    if (wx_ != twx_ || wy_ != twy_) {
        if (!animations()) {
            wx_ = twx_, wy_ = twy_;
        } else {
            kit::approach(wx_, twx_, dt, .08, .3), kit::approach(wy_, twy_, dt, .08, .3);
        }
        top = bottom = true;
    }
    if (tool_anim_ != double(tool)) {
        if (!animations()) {
            tool_anim_ = double(tool);
        } else {
            kit::approach(tool_anim_, double(tool), dt, .06, .01);
        }
        bottom = true;
    }
    for (double& p : press_) {
        if (p > 0) {
            if (!animations()) {
                p = 0;
            } else {
                kit::approach(p, 0, dt, .07, .02);
            }
            bottom = true;
        }
    }
    if (drawing_ || erasing_ || panning_) {
        animate(); // a frame a step while the finger writes
    }
    if (top) {
        redraw(Screen::Top);
    }
    if (bottom) {
        redraw(Screen::Bottom);
    }
    if (top || bottom) {
        animate();
    }
}

void Notes::writing_touch(const kit::Input& in) {
    const auto& t = in.touch;
    const Box wb = write_box();
    const View v = bottom_view();
    auto page_x = [&](double x) {
        return (x - v.dx) / v.k + v.ox;
    };
    auto page_y = [&](double y) {
        return (y - v.dy) / v.k + v.oy;
    };

    // Two fingers move the window (where the kit reports every finger).
    if (in.fingers.size() >= 2) {
        double cx = 0, cy = 0;
        for (const auto& f : in.fingers) {
            cx += f.x, cy += f.y;
        }
        cx /= double(in.fingers.size()), cy /= double(in.fingers.size());
        if (drawing_) {
            drawing_ = false, stroke_.pts.clear(); // the first finger's start was not writing
        }
        if (erasing_) {
            erase_end();
        }
        if (panning_) {
            move_window(twx_ - (cx - pan_x_) / zoom, twy_ - (cy - pan_y_) / zoom, true);
        }
        panning_ = true, pan_x_ = cx, pan_y_ = cy;
        advance_at_ = 0;
        return;
    }
    if (panning_) {
        if (!t.down || t.ended) {
            panning_ = false;
        }
        return;
    }

    if (t.began) {
        advance_at_ = 0;
        if (wb.contains(t.start_x, t.start_y)) {
            const double px = page_x(t.start_x), py = page_y(t.start_y);
            if (tool == Tool::Pen || tool == Tool::Marker) {
                pen_down(px, py, now());
            } else if (tool == Tool::Eraser) {
                erasing_ = true;
                erase_hidden_.assign(page().items.size(), false);
                erase_at(px, py);
            }
        }
    }
    // Every sample the kit has for this step (smooth curves on fast strokes); the step's last position otherwise.
    if (drawing_ || erasing_) {
        bool used = false;
        for (const auto& s : in.touches) {
            if (in.fingers.size() > 1 || s.phase == 0) {
                continue;
            }
            used = true;
            const double px = page_x(s.x), py = page_y(s.y);
            if (drawing_) {
                pen_move(px, py, s.ms ? s.ms : now());
            } else {
                erase_at(px, py);
            }
        }
        if (!used && (t.down || t.ended)) {
            const double px = page_x(t.x), py = page_y(t.y);
            if (drawing_) {
                pen_move(px, py, now());
            } else {
                erase_at(px, py);
            }
        }
    }
    if (t.ended) {
        if (drawing_) {
            pen_up();
        } else if (erasing_) {
            erase_end();
        } else if (t.tap() && tool == Tool::Text && wb.contains(t.x, t.y)) {
            const double px = page_x(t.x), py = page_y(t.y);
            int hit = -1;
            for (int i = int(page().items.size()) - 1; i >= 0 && hit < 0; i--) {
                const Item& it = page().items[size_t(i)];
                if (it.kind != 't') {
                    continue;
                }
                float x0, y0, x1, y1;
                it.bounds(x0, y0, x1, y1,
                          [&](const std::string& s) { return text_.width(font(), s, notes::text_size); });
                if (px >= x0 - 12 && px <= x1 + 12 && py >= y0 - 12 && py <= y1 + 12) {
                    hit = i;
                }
            }
            if (hit >= 0) {
                open_text(hit, 0, 0);
            } else {
                open_text(-1, px, notes::snap_baseline(py + notes::line_gap * .3));
            }
        } else if (t.tap() && !wb.contains(t.start_x, t.start_y)) {
            toolbar_tap(t.x, t.y);
        }
    }
}

void Notes::pen_down(double x, double y, uint32_t ms) {
    drawing_ = true;
    stroke_ = Item{};
    stroke_.tool = tool == Tool::Marker ? 'm' : 'p';
    stroke_.colour = colour;
    const double w = tool == Tool::Marker ? notes::marker_width : notes::pen_width * 1.05;
    stroke_.pts.push_back({float(x), float(y), float(w)});
    last_x_ = x, last_y_ = y, last_w_ = w, last_ms_ = ms;
    redraw();
}

// A new point once the finger has gone a little way; the pen's width follows its speed (quick is thin, slow is
// full), smoothed so it swells and thins rather than jumps.
void Notes::pen_move(double x, double y, uint32_t ms) {
    x = std::clamp(x, 0.0, double(notes::page_w)), y = std::clamp(y, 0.0, double(notes::page_h));
    const double d = std::hypot(x - last_x_, y - last_y_);
    if (d < 1.6) {
        return;
    }
    double w = notes::marker_width;
    if (stroke_.tool == 'p') {
        const double secs = std::max(.004, (ms - last_ms_) / 1000.0);
        const double speed = d / secs; // page units a second
        const double want = notes::pen_width * std::clamp(1.3 - .7 * std::min(1.0, speed / 900), .62, 1.3);
        w = last_w_ * .6 + want * .4;
    }
    stroke_.pts.push_back({float(x), float(y), float(w)});
    last_x_ = x, last_y_ = y, last_w_ = w, last_ms_ = ms;
    redraw();
}

void Notes::pen_up() {
    drawing_ = false;
    if (stroke_.pts.empty()) {
        return;
    }
    notes::smooth(stroke_.pts);
    if (stroke_.tool == 'p' && stroke_.pts.size() > 2) {
        stroke_.pts.back().w *= .7f; // the pen lifts: a taper
    }
    Op op;
    op.added.push_back({int(page().items.size()), stroke_});
    float x0, y0, x1, y1;
    stroke_.bounds(x0, y0, x1, y1, [](const std::string&) { return 0; });
    stroke_.pts.clear();
    commit(std::move(op));
    // Writing near the window's right edge: after a short pause it slides on, like the next word on a line.
    if (x1 > twx_ + ww() * .7) {
        advance_at_ = now() + 450;
        last_x_ = x1;
        wake_in(460);
    }
}

void Notes::maybe_advance() {
    if (!advance_at_ || int32_t(now() - advance_at_) < 0 || drawing_) {
        return;
    }
    advance_at_ = 0;
    if (twx_ + ww() >= notes::page_w - 1) {
        next_line(); // the end of the line: the next one
    } else {
        move_window(last_x_ - ww() * .25, twy_);
    }
}

void Notes::erase_at(double x, double y) {
    erase_x_ = x, erase_y_ = y;
    const double r = 14;
    auto& items = page().items;
    if (erase_hidden_.size() != items.size()) {
        erase_hidden_.resize(items.size(), false);
    }
    bool any = false;
    for (size_t i = 0; i < items.size(); i++) {
        if (erase_hidden_[i]) {
            continue;
        }
        const Item& it = items[i];
        bool hit = false;
        if (it.kind == 's') {
            hit = notes::stroke_hit(it, x, y, r);
        } else {
            float x0, y0, x1, y1;
            it.bounds(x0, y0, x1, y1, [&](const std::string& s) { return text_.width(font(), s, notes::text_size); });
            hit = x >= x0 - r && x <= x1 + r && y >= y0 - r && y <= y1 + r;
        }
        if (hit) {
            erase_hidden_[i] = true, any = true;
        }
    }
    if (any) {
        haptic(Haptic::Tick);
        gen_++;
    }
    redraw();
}

void Notes::erase_end() {
    erasing_ = false;
    erase_x_ = erase_y_ = -1;
    Op op;
    for (size_t i = 0; i < erase_hidden_.size() && i < page().items.size(); i++) {
        if (erase_hidden_[i]) {
            op.removed.push_back({int(i), page().items[i]});
        }
    }
    erase_hidden_.clear();
    gen_++;
    if (!op.removed.empty()) {
        commit(std::move(op));
    }
    redraw();
}

void Notes::toolbar_tap(int x, int y) {
    if (tool_track.contains(x, y)) {
        set_tool(Tool(std::clamp((x - tool_track.x) * tool_count / tool_track.w, 0, tool_count - 1)));
        return;
    }
    for (int i = 0; i < notes::colours; i++) {
        if (Box{colour_x + i * colour_w, tool_track.y, colour_w, tool_track.h}.contains(x, y)) {
            colour = i;
            if (tool == Tool::Eraser) {
                tool = Tool::Pen;
            }
            haptic(Haptic::Select);
            save_soon();
            redraw();
            return;
        }
    }
    auto grown = [](Box b) {
        return Box{b.x - 3, b.y - 6, b.w + 6, b.h + 12};
    };
    if (grown(undo_box).contains(x, y)) {
        press_[0] = 1, undo(true);
    } else if (grown(redo_box).contains(x, y)) {
        press_[1] = 1, undo(false);
    } else if (grown(newline_box).contains(x, y)) {
        press_[2] = 1, next_line();
    } else if (grown(menu_box).contains(x, y)) {
        press_[3] = 1;
        menu_ = true, delete_armed_ = false, menu_focus_ = 0;
        haptic(Haptic::Select);
        redraw();
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Turning pages across the hinge.

void Notes::flip(int dir) {
    if (drawing_) {
        pen_up();
    }
    if (erasing_) {
        erase_end();
    }
    int to = cur + dir;
    if (to < 0) {
        haptic(Haptic::Edge);
        return;
    }
    if (to >= int(pages.size())) {
        if (page().empty()) {
            haptic(Haptic::Edge);
            toast(tr_("This page is empty"), 0);
            return;
        }
        pages.push_back(new_page(page().paper));
        toast(tr_("New page"), 1);
    }
    advance_at_ = 0;
    haptic(Haptic::Select);
    // The page leaving, as the top panel shows it now.
    Canvas probe;
    probe.resize(1, 1, top_layer_.scale() > 0 ? top_layer_.scale() : 1);
    if (top_layer_.w() == 0) {
        top_page(probe);
    }
    old_layer_ = top_page(probe);
    cur = to;
    enter_page(false);
    top_gen_ = -1;
    const Canvas& fresh = top_page(probe);
    fly_layer_ = dir > 0 ? fresh : old_layer_;
    save_soon();
    redraw();
    if (!animations()) {
        return;
    }
    flipping_ = true;
    flip_dir_ = dir;
    flip_t0_ = now();
    kit::Flight f;
    f.seconds = flip_seconds;
    f.arc = 0;
    if (dir > 0) { // forward: the new page rises from the bottom panel through the hinge onto the top
        f.from_screen = Screen::Bottom, f.from = flip_low;
        f.to_screen = Screen::Top, f.to = page_box;
    } else { // back: the page drops through the hinge onto the bottom panel; the one before comes down from above
        f.from_screen = Screen::Top, f.from = page_box;
        f.to_screen = Screen::Bottom, f.to = flip_low;
    }
    f.draw = [this](Canvas& c, const Box& at, double) {
        const auto& l = look();
        play::soft_round(c, at.x + 2, at.y + 8, at.w, at.h, 6, l.shadow(), l.dark ? 120 : 60);
        notes::blit_scaled(c, fly_layer_, at);
    };
    f.landed = [this] {
        land_flip();
    };
    fly(f);
}

void Notes::land_flip() {
    flipping_ = false;
    haptic(Haptic::Tick);
    redraw();
}

// ---------------------------------------------------------------------------------------------------------------
// Typing.

void Notes::open_text(int index, double x, double baseline) {
    if (drawing_) {
        pen_up();
    }
    auto& items = page().items;
    if (index >= 0) {
        edit_index_ = index;
        edit_new_ = false;
        edit_before_ = items[size_t(index)];
    } else {
        Item it;
        it.kind = 't';
        it.colour = colour;
        it.x = float(std::clamp(x, 8.0, notes::page_w - 60.0));
        it.y = float(baseline);
        items.push_back(it);
        edit_index_ = int(items.size()) - 1;
        edit_new_ = true;
    }
    keyboard_open_ = true;
    kb_.multiline = true;
    kb_.set_text(items[size_t(edit_index_)].text);
    kb_.top = 0;
    kb_.top = 478 - kb_.bounds().h + 6; // the keys along the bottom edge, the page's line above them
    text_input(true);
    saved_wx_ = twx_, saved_wy_ = twy_;
    prev_text_ = kb_.text, prev_cursor_ = kb_.cursor;
    follow_caret();
    wx_ = twx_, wy_ = twy_;
    gen_++;
    haptic(Haptic::Select);
    redraw();
}

void Notes::follow_caret() {
    const Item& it = page().items[size_t(edit_index_)];
    const std::string before = it.text.substr(0, size_t(std::clamp(kb_.cursor, 0, int(it.text.size()))));
    const size_t nl = before.rfind('\n');
    const int line = int(std::count(before.begin(), before.end(), '\n'));
    const double base = it.y + double(line) * notes::line_gap;
    const double caret =
        it.x + text_.width(font(), nl == std::string::npos ? before : before.substr(nl + 1), notes::text_size);
    double x = twx_;
    if (caret > x + ww() * .85) {
        x = caret - ww() * .6;
    }
    if (caret < x + 24) {
        x = std::max(double(it.x) - 24, caret - ww() * .3);
    }
    move_window(x, line_wy(base));
}

void Notes::close_text(bool keep) {
    const int line = baseline_now(); // the line typed on, before the window grows back
    keyboard_open_ = false;
    text_input(false);
    auto& items = page().items;
    Item now_item = items[size_t(edit_index_)];
    if (!keep) {
        now_item = edit_new_ ? Item{} : edit_before_; // cancelled: as it was
    }
    // Back to how the page was, then the change as one undoable step.
    if (edit_new_) {
        items.erase(items.begin() + edit_index_);
    } else {
        items[size_t(edit_index_)] = edit_before_;
    }
    Op op;
    const bool empty = now_item.text.find_first_not_of(" \n") == std::string::npos;
    if (!edit_new_ && (empty || now_item.text != edit_before_.text)) {
        op.removed.push_back({edit_index_, edit_before_});
    }
    if (!empty && (edit_new_ || now_item.text != edit_before_.text)) {
        op.added.push_back({edit_index_, now_item});
    }
    edit_index_ = -1;
    gen_++;
    commit(std::move(op));
    // The window back to its writing height: on the line under what was typed (as a typewriter does), or on the
    // same line when nothing was kept or the page has no line left.
    const int after = int(std::lround(now_item.y)) + int(now_item.lines().size()) * notes::line_gap;
    if (keep && !empty && after <= notes::last_line) {
        move_window(notes::margin_x - 40, line_wy(after), true);
    } else {
        move_window(twx_, line_wy(line), true);
    }
    haptic(Haptic::Back);
}

// SELECT: type on the window's line. A typed block already on it opens again with the cursor at its end; otherwise a
// new one starts after whatever is written there.
void Notes::type_here() {
    const int base = baseline_now();
    auto width = [&](const std::string& s) {
        return text_.width(font(), s, notes::text_size);
    };
    const auto& items = page().items;
    for (int i = int(items.size()) - 1; i >= 0; i--) {
        const Item& it = items[size_t(i)];
        if (it.kind != 't') {
            continue;
        }
        const int lines = int(it.lines().size());
        if (base >= int(std::lround(it.y)) && base <= int(std::lround(it.y)) + (lines - 1) * notes::line_gap) {
            return open_text(i, 0, 0);
        }
    }
    double x = std::max(twx_ + 16, notes::margin_x + 12.0);
    for (const Item& it : items) {
        float x0, y0, x1, y1;
        it.bounds(x0, y0, x1, y1, width);
        if (y1 > base - notes::text_size * .8 && y0 < base + notes::text_size * .25) {
            x = std::max(x, double(x1) + 24);
        }
    }
    if (x > notes::page_w - 200) { // the line is full: the next one
        if (base + notes::line_gap > notes::last_line) {
            haptic(Haptic::Edge);
            toast(tr_("The last line: R turns to a new page"), 0);
            return;
        }
        open_text(-1, notes::margin_x + 12.0, base + notes::line_gap);
        return;
    }
    open_text(-1, x, base);
}

// The line the cursor is on reached the page's right edge: it breaks at its last space (or before the character
// just typed), as a new line. False when there is nothing to break.
bool Notes::wrap_line() {
    const Item& it = page().items[size_t(edit_index_)];
    std::string& text = kb_.text;
    const int cursor = std::clamp(kb_.cursor, 0, int(text.size()));
    const size_t line_start = cursor == 0 ? 0 : (text.rfind('\n', size_t(cursor - 1)) + 1);
    size_t line_end = text.find('\n', size_t(cursor));
    if (line_end == std::string::npos) {
        line_end = text.size();
    }
    const std::string line = text.substr(line_start, line_end - line_start);
    constexpr double right = notes::page_w - 40;
    if (it.x + text_.width(font(), line, notes::text_size) <= right) {
        return false;
    }
    // The last space before the cursor that leaves a part that fits.
    for (size_t at = size_t(cursor); at > line_start; at--) {
        if (text[at - 1] != ' ') {
            continue;
        }
        if (it.x + text_.width(font(), text.substr(line_start, at - 1 - line_start), notes::text_size) > right) {
            continue;
        }
        text[at - 1] = '\n';
        return true;
    }
    // One long word: break before the character just typed (its first byte).
    size_t at = size_t(cursor);
    if (at > line_start) {
        at--;
    }
    while (at > line_start && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80) {
        at--;
    }
    if (at <= line_start) {
        return false;
    }
    text.insert(at, "\n");
    kb_.cursor = cursor + 1;
    return true;
}

void Notes::typing_input(const kit::Input& in) {
    const int r = kb_.update(in);
    // Done and B both keep what was typed (it is one step Undo takes back): B is Undo everywhere else in Notes, so
    // a paragraph is never thrown away by habit.
    if (r == kit::Keyboard::Done || r == kit::Keyboard::Cancelled) {
        edit_text() = kb_.text;
        close_text(true);
        return;
    }
    if (r == kit::Keyboard::Typed) {
        // At the page's right edge the line wraps, as a new line would (the window follows).
        wrap_line();
        // A new line only while the page has room for it.
        const Item& it = page().items[size_t(edit_index_)];
        const int lines = 1 + int(std::count(kb_.text.begin(), kb_.text.end(), '\n'));
        if (it.y + double(lines - 1) * notes::line_gap > notes::last_line) {
            kb_.text = prev_text_, kb_.cursor = prev_cursor_;
            haptic(Haptic::Edge);
        } else {
            haptic(Haptic::Key);
        }
        edit_text() = kb_.text;
        page().dirty = true; // what is typed is kept even if the app is closed mid-word
        save_soon();
    }
    prev_text_ = kb_.text, prev_cursor_ = kb_.cursor;
    if (r != kit::Keyboard::None) {
        gen_++;
        follow_caret();
        redraw();
    }
    // A tap on the page above the keys: done.
    const auto& t = in.touch;
    if (t.tap() && write_box().contains(t.x, t.y) && !kb_.hit(t.x, t.y)) {
        edit_text() = kb_.text;
        close_text(true);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// The page sheet.

void Notes::menu_input(const kit::Input& in) {
    auto close = [&] {
        menu_ = false;
        haptic(Haptic::Back);
        redraw();
    };
    if (in.pressed(Button::B) || in.pressed(Button::Start)) {
        return close();
    }
    // Two columns, the last item across both.
    const int last = menu_items - 1;
    if (in.pressed(Button::Up)) {
        menu_focus_ = menu_focus_ == last ? last - 2 : menu_focus_ < 2 ? last : menu_focus_ - 2, redraw(Screen::Bottom);
    }
    if (in.pressed(Button::Down)) {
        menu_focus_ = menu_focus_ == last ? 0 : std::min(last, menu_focus_ + 2), redraw(Screen::Bottom);
    }
    if ((in.pressed(Button::Left) || in.pressed(Button::Right)) && menu_focus_ != last) {
        menu_focus_ ^= 1, redraw(Screen::Bottom);
    }
    if (in.pressed(Button::Up) || in.pressed(Button::Down) || in.pressed(Button::Left) || in.pressed(Button::Right)) {
        if (menu_focus_ != 1) {
            delete_armed_ = false;
        }
        haptic(Haptic::Tick);
    }
    if (in.pressed(Button::A)) {
        menu_action(menu_focus_);
    }
    if (in.pressed(Button::L) || in.pressed(Button::R)) {
        menu_ = false;
        flip(in.pressed(Button::L) ? -1 : 1);
        return;
    }
    const auto& t = in.touch;
    if (t.tap()) {
        if (sheet_close.contains(t.x, t.y) || !sheet_box.contains(t.x, t.y)) {
            return close();
        }
        for (int i = 0; i < menu_items; i++) {
            if (menu_item(i).contains(t.x, t.y)) {
                show_focus_ = false;
                menu_focus_ = i;
                menu_action(i);
            }
        }
    }
}

void Notes::menu_action(int i) {
    if (i != 1) {
        delete_armed_ = false;
    }
    switch (i) {
    case 0: { // a new page after this one (an empty page is a new page already)
        const bool next_empty = cur + 1 < int(pages.size()) && pages[size_t(cur + 1)].empty();
        if (page().empty() || next_empty) {
            menu_ = false;
            if (next_empty) {
                flip(1);
            } else {
                haptic(Haptic::Edge);
                toast(tr_("This page is empty"), 0);
            }
            redraw();
            return;
        }
        pages.insert(pages.begin() + cur + 1, new_page(page().paper));
        menu_ = false;
        haptic(Haptic::Select);
        toast(tr_("New page"), 1);
        save_soon();
        flip(1);
        return;
    }
    case 1: // delete: a second press confirms
        if (!delete_armed_) {
            delete_armed_ = true;
            haptic(Haptic::Hold);
            break;
        }
        delete_armed_ = false;
        dropped_.push_back(page().id);
        pages.erase(pages.begin() + cur);
        if (pages.empty()) {
            pages.push_back(new_page(Paper::Lined));
        }
        cur = std::min(cur, int(pages.size()) - 1);
        enter_page(false);
        thumbs_.clear();
        haptic(Haptic::Back);
        toast(tr_("Page deleted"), 0);
        save_soon();
        break;
    case 2:
    case 3: { // move earlier / later
        const int to = cur + (i == 2 ? -1 : 1);
        if (to < 0 || to >= int(pages.size())) {
            haptic(Haptic::Edge);
            break;
        }
        std::swap(pages[size_t(cur)], pages[size_t(to)]);
        cur = to;
        haptic(Haptic::Select);
        save_soon();
        break;
    }
    case 4: // paper
        page().paper = Paper((int(page().paper) + 1) % 3);
        page().dirty = true;
        page().version++;
        gen_++;
        haptic(Haptic::Select);
        save_soon();
        break;
    case 5: // the ink for the pen, the marker and typing
        colour = (colour + 1) % notes::colours;
        if (tool == Tool::Eraser) {
            tool = Tool::Pen;
        }
        haptic(Haptic::Select);
        save_soon();
        break;
    case 6: {
        const std::string path = export_page();
        if (path.empty()) {
            toast(tr_("Could not export the page"), 3);
            haptic(Haptic::Error);
        } else {
            last_export_ = path; // the sheet's footer says where (a toast would cover its title)
            haptic(Haptic::Select);
        }
        break;
    }
    default:
        break;
    }
    redraw();
}

// The page as a 1600 x 1200 PNG on light paper, in $RGDS_APP_DATA/exports/.
std::string Notes::export_page() {
    Canvas out(notes::page_w, notes::page_h);
    View v;
    notes::RenderOptions o;
    o.dark = false;
    render_page(out, page(), v, o);
    std::error_code ec;
    const fs::path dir = fs::path(data) / "exports";
    fs::create_directories(dir, ec);
    char stamp[32] = "";
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tm);
    std::string name = "notes-page-" + std::to_string(cur + 1) + "-" + stamp;
    fs::path path = dir / (name + ".png");
    for (int n = 2; fs::exists(path, ec); n++) {
        path = dir / (name + "-" + std::to_string(n) + ".png");
    }
    return notes::PngWriter::write(path.string(), out) ? path.string() : "";
}

// ---------------------------------------------------------------------------------------------------------------
// Drawing.

const Canvas& Notes::top_page(Canvas& like) {
    const bool dark = look().dark;
    if (top_gen_ == gen_ && top_dark_ == dark && top_layer_.w() == page_box.w && top_layer_.scale() == like.scale()) {
        return top_layer_;
    }
    top_layer_.resize_like(like, page_box.w, page_box.h);
    View v;
    v.k = top_k;
    render_page(top_layer_, page(), v, render_options());
    top_gen_ = gen_, top_dark_ = dark;
    return top_layer_;
}

const Canvas& Notes::thumb(Canvas& like, const Page& p) {
    Thumb& t = thumbs_[p.id];
    const bool dark = look().dark;
    if (t.version == p.version && t.dark == dark && t.c.w() == thumb_w && t.c.scale() == like.scale() &&
        !(keyboard_open_ && &p == &page())) {
        return t.c;
    }
    t.c.resize_like(like, thumb_w, thumb_h);
    View v;
    v.k = double(thumb_w) / notes::page_w;
    notes::RenderOptions o;
    o.dark = dark;
    render_page(t.c, p, v, o);
    t.version = p.version, t.dark = dark;
    return t.c;
}

void Notes::draw_live(Canvas& c, const View& v) {
    if (!drawing_ || stroke_.pts.empty()) {
        return;
    }
    const notes::Inks k = notes::inks(look().dark);
    const Rgb col = stroke_.tool == 'm' ? play::mix(k.paper, k.ink[stroke_.colour], 96) : k.ink[stroke_.colour];
    notes::draw_stroke(c, stroke_, v, col);
}

void Notes::draw_top(Canvas& c) {
    const auto& l = look();
    c.fill(l.background);
    const Canvas& pg = top_page(c);

    // The page (sliding off or in while it turns), with a soft shadow.
    double dy = 0;
    if (flipping_) {
        const double t = std::clamp((now() - flip_t0_) / (flip_seconds * 1000), 0.0, 1.0);
        const double travel = page_box.y + page_box.h + 24;
        dy = flip_dir_ > 0 ? -kit::ease_in_out(t) * travel : -(1 - kit::ease_in_out(t)) * travel;
    }
    const int py = page_box.y + int(std::lround(dy));
    const Canvas& shown = flipping_ && flip_dir_ > 0 ? old_layer_ : pg;
    play::soft_round(c, page_box.x + 2, py + 6, page_box.w, page_box.h, 8, l.shadow(), l.dark ? 110 : 40);
    c.paste(shown, page_box.x, py);
    if (l.dark) { // dark paper on a dark ground: a hairline edge
        c.fill_rect(page_box.x - 1, py - 1, page_box.w + 2, 1, l.line);
        c.fill_rect(page_box.x - 1, py + page_box.h, page_box.w + 2, 1, l.line);
        c.fill_rect(page_box.x - 1, py, 1, page_box.h, l.line);
        c.fill_rect(page_box.x + page_box.w, py, 1, page_box.h, l.line);
    }

    if (!flipping_) {
        // Where the writing window is: a frame on the page.
        const View v = top_view();
        const int x0 = int(std::lround(v.x(wx_))), y0 = int(std::lround(v.y(wy_)));
        const int x1 = int(std::lround(v.x(wx_ + ww()))), y1 = int(std::lround(v.y(wy_ + wh())));
        c.rounded_rect(x0, y0, x1 - x0, y1 - y0, 4, l.accent, 34);
        c.fill_rect(x0, y0, x1 - x0, 2, l.accent);
        c.fill_rect(x0, y1 - 2, x1 - x0, 2, l.accent);
        c.fill_rect(x0, y0, 2, y1 - y0, l.accent);
        c.fill_rect(x1 - 2, y0, 2, y1 - y0, l.accent);
        draw_live(c, v);
        if (erasing_ && erase_x_ >= 0) {
            play::disc(c, int(v.x(erase_x_)), int(v.y(erase_y_)), 5, l.accent, 140);
        }
    }

    // The notebook: every page as a thumbnail, this one lit.
    const int n = int(pages.size());
    const std::string count = std::to_string(cur + 1) + " / " + std::to_string(n);
    kit::text(c, font(), strip_box.x + strip_box.w / 2, font().centred(16, strip_box.y + 14), count, 16, l.muted, 0);
    const int fits = (strip_box.y + strip_box.h - strip_first) / thumb_step;
    const int first = std::clamp(cur - fits / 2, 0, std::max(0, n - fits));
    for (int i = first; i < std::min(n, first + fits); i++) {
        const int y = strip_first + (i - first) * thumb_step;
        const bool lit = i == cur;
        if (lit) {
            c.rounded_rect(strip_box.x - 3, y - 3, thumb_w + 6, thumb_h + 6, 6, l.accent);
        } else {
            c.rounded_rect(strip_box.x - 1, y - 1, thumb_w + 2, thumb_h + 2, 4, l.line);
        }
        c.paste(thumb(c, pages[size_t(i)]), strip_box.x, y);
        if (flipping_ && lit) {
            c.fill_rect(strip_box.x, y, thumb_w, thumb_h, l.accent, 60);
        }
    }
    if (first > 0) {
        c.fill_rect(strip_box.x + 20, strip_first - 8, 16, 3, l.muted, 160);
    }
    if (first + fits < n) {
        c.fill_rect(strip_box.x + 20, strip_first + fits * thumb_step - 4, 16, 3, l.muted, 160);
    }

    std::vector<kit::Hint> hints, more;
    if (menu_) {
        hints = {{"A", tr_("Choose")}, {"B", tr_("Close")}, {"L R", tr_("Turn page")}};
    } else if (keyboard_open_) {
        hints = {{"X", tr_("Delete")}, {"Y", tr_("Shift")}, {"B START", tr_("Done")}};
    } else {
        hints = {{"L R", tr_("Pages")}, {"B", tr_("Undo")}, {"X", tr_("Redo")}, {"Y", tr_("Tool")}};
        more = {{"A", tr_("New line")}, {"SELECT", tr_("Type")}, {"START", tr_("Menu")}};
    }
    if (more.empty()) {
        kit::key_hints(c, l, font(), 320, (top_hints_cy + top_hints_cy2) / 2, hints, 0, 16);
    } else {
        kit::key_hints(c, l, font(), 320, top_hints_cy, hints, 0, 16);
        // The second row: the keys, then how the window moves without them.
        const std::string fingers = tr_("Two fingers move the page");
        const int gap = 24, w = kit::key_hints(c, l, font(), -1000, top_hints_cy2, more, -1, 16);
        const int fw = font().measure(fingers, 16), x = 320 - (w + gap + fw) / 2;
        kit::key_hints(c, l, font(), x, top_hints_cy2, more, -1, 16);
        kit::text(c, font(), x + w + gap, font().centred(16, top_hints_cy2), fingers, 16, l.muted);
    }
}

void Notes::draw_bottom(Canvas& c) {
    const auto& l = look();
    play::backdrop(c, l);
    const Box wb = write_box();

    if (!flipping_) {
        // The magnified window onto the page, rendered again only when the page or the window changed.
        const bool dark = l.dark;
        if (view_gen_ != gen_ || view_dark_ != dark || view_x_ != wx_ || view_y_ != wy_ || view_box_.h != wb.h ||
            view_layer_.scale() != c.scale()) {
            view_layer_.resize_like(c, wb.w, wb.h);
            View v;
            v.ox = wx_, v.oy = wy_, v.k = zoom;
            render_page(view_layer_, page(), v, render_options());
            view_gen_ = gen_, view_dark_ = dark, view_x_ = wx_, view_y_ = wy_, view_box_ = wb;
        }
        c.paste(view_layer_, wb.x, wb.y);
        const View v = bottom_view();
        draw_live(c, v);
        if (erasing_ && erase_x_ >= 0) {
            const int ex = int(v.x(erase_x_)), ey = int(v.y(erase_y_));
            play::disc(c, ex, ey, 30, l.accent, 60);
            play::disc(c, ex, ey, 28, notes::inks(l.dark).paper, 120);
        }
        // An empty page says what it is for.
        if (page().empty() && !drawing_ && !keyboard_open_) {
            kit::text(c, font(), 320, 64, tr_("Write here with your finger"), 20, l.muted, 0, 200);
            kit::text(c, font(), 320, 92, tr_("Two fingers move the page"), 16, l.muted, 0, 170);
        }
        // Where the window stands on the page: a thin rule along the bottom edge.
        const double fx = wx_ / notes::page_w, fw = ww() / notes::page_w;
        c.fill_rect(0, wb.y + wb.h - 3, 640, 3, l.line, 160);
        c.fill_rect(int(fx * 640), wb.y + wb.h - 3, std::max(8, int(fw * 640)), 3, l.accent);
        c.fill_rect(0, wb.y + wb.h, 640, 1, l.shadow(), l.dark ? 120 : 50);
    }

    if (keyboard_open_) {
        c.fill_rect(0, wb.y + wb.h + 1, 640, 480 - wb.h - 1, l.background, 140);
        kb_.draw(c, l, font());
    } else {
        draw_toolbar(c);
    }
    if (menu_) {
        draw_sheet(c);
    }
}

void Notes::draw_toolbar(Canvas& c) {
    const auto& l = look();
    // The tools: a sunken track, the pill on the one in hand.
    const Box t = tool_track;
    play::sunken(c, l, t, 16);
    const int cell = t.w / tool_count;
    const int pill_x = t.x + 3 + int(std::lround(tool_anim_ * cell));
    play::raised(c, l, pill_x, t.y + 3, cell - 6, t.h - 6, 13, l.accent, 0, false);
    for (int i = 0; i < tool_count; i++) {
        const double lit = 1 - std::min(1.0, std::abs(tool_anim_ - i));
        draw_glyph(c, i, t.x + cell * i + cell / 2, t.y + t.h / 2, play::mix(l.muted, l.on_accent, int(lit * 256)));
    }
    // The inks.
    const notes::Inks k = notes::inks(l.dark);
    for (int i = 0; i < notes::colours; i++) {
        const int cx = colour_x + i * colour_w + colour_w / 2, cy = t.y + t.h / 2;
        const bool on = i == colour && tool != Tool::Eraser;
        if (on) {
            play::disc(c, cx, cy, 20, l.accent);
        }
        play::disc(c, cx, cy, on ? 17 : 16, on ? l.background : l.line);
        play::disc(c, cx, cy, 14, k.paper);
        play::disc(c, cx, cy, on ? 11 : 10, k.ink[i], tool == Tool::Eraser ? 110 : 255);
    }
    if (show_focus_) { // the pad's keys, for whoever writes with buttons too
        kit::key_badge(c, l, font(), t.x + t.w - 18, t.y - 4, "Y");
    }
    // Undo, redo, next line, the page sheet.
    const Box boxes[4] = {undo_box, redo_box, newline_box, menu_box};
    const bool enabled[4] = {!page().undo.empty(), !page().redo.empty(), true, true};
    for (int i = 0; i < 4; i++) {
        const Box& b = boxes[i];
        play::raised(c, l, b.x, b.y, b.w, b.h, 14, l.panel, press_[i]);
        const Rgb ink = enabled[i] ? l.ink : play::mix(l.panel, l.muted, 120);
        draw_glyph(c, 4 + i, b.x + b.w / 2, b.y + b.h / 2 + int(std::lround(2 * press_[i])), ink);
    }
}

void Notes::draw_sheet(Canvas& c) {
    const auto& l = look();
    c.fill_rect(0, 0, 640, 480, l.dark ? Rgb{0, 0, 0} : l.background, l.dark ? 150 : 170);
    play::soft_round(c, sheet_box.x, sheet_box.y + 6, sheet_box.w, sheet_box.h, 18, l.shadow(), l.dark ? 120 : 50);
    play::card(c, l, sheet_box, false, 18);
    const std::string title = tr_("Page {0} of {1}", std::to_string(cur + 1), std::to_string(pages.size()));
    kit::text(c, font(), sheet_box.x + 24, font().centred(28, 58), title, 28, l.ink);
    // Close.
    {
        const Box b = sheet_close;
        const int cx = b.x + b.w / 2, cy = b.y + b.h / 2;
        play::disc(c, cx, cy, 20, play::mix(l.panel, l.line, 120));
        kit::line(c, cx - 7, cy - 7, cx + 7, cy + 7, 2.6, l.ink);
        kit::line(c, cx - 7, cy + 7, cx + 7, cy - 7, 2.6, l.ink);
    }
    const std::string paper = page().paper == Paper::Lined    ? tr_("Lined")
                              : page().paper == Paper::Dotted ? tr_("Dotted")
                                                              : tr_("Plain");
    const char* ink_names[notes::colours] = {"Black", "Blue", "Red", "Green"};
    const std::string labels[menu_items] = {tr_("New page"),
                                            delete_armed_ ? tr_("Press again to delete") : tr_("Delete page"),
                                            tr_("Move earlier"),
                                            tr_("Move later"),
                                            tr_("Paper") + ": " + paper,
                                            tr_("Ink") + ": " + tr_(ink_names[colour]),
                                            tr_("Export PNG")};
    for (int i = 0; i < menu_items; i++) {
        const Box b = menu_item(i);
        const bool focus = show_focus_ && i == menu_focus_;
        const bool disabled = (i == 2 && cur == 0) || (i == 3 && cur + 1 >= int(pages.size()));
        Rgb fill = l.panel;
        if (i == 1 && delete_armed_) {
            fill = Rgb{214, 60, 64};
        }
        if (focus) {
            c.rounded_rect(b.x - 4, b.y - 4, b.w + 8, b.h + 8, 18, l.accent);
            c.rounded_rect(b.x - 2, b.y - 2, b.w + 4, b.h + 4, 16, l.background);
        }
        play::raised(c, l, b.x, b.y, b.w, b.h, 14, fill);
        const Rgb ink = disabled ? play::mix(fill, l.muted, 140) : kit::Look::ink_on(fill);
        if (i == 5) { // the ink: a swatch of it
            const notes::Inks k = notes::inks(l.dark);
            play::disc(c, b.x + 34, b.y + b.h / 2, 14, l.line);
            play::disc(c, b.x + 34, b.y + b.h / 2, 12, k.paper);
            play::disc(c, b.x + 34, b.y + b.h / 2, 9, k.ink[colour]);
        } else {
            draw_glyph(c, i == 6 ? 13 : 8 + i, b.x + 34, b.y + b.h / 2, ink);
        }
        const std::string s = font().fit(labels[i], 20, b.w - 76);
        kit::text(c, font(), b.x + 62, font().centred(20, b.y + b.h / 2), s, 20, ink);
    }
    // Where exports go, as the Files app names it (Card is the card's root there; the USB connection reaches it too).
    const std::string folder = place_name((fs::path(data) / "exports").string());
    const std::string first = last_export_.empty() ? tr_("Export saves the page as a picture in")
                                                   : tr_("Saved {0} in", fs::path(last_export_).filename().string());
    kit::text(c, font(), sheet_box.x + 24, 414, font().fit(first, 16, sheet_box.w - 48), 16, l.muted);
    kit::text(c, font(), sheet_box.x + 24, 438, font().fit(folder, 16, sheet_box.w - 48), 16, l.ink);
}

// The app's little drawings: 0 pen, 1 marker, 2 eraser, 3 text, 4 undo, 5 redo, 6 next line, 7 pages,
// 8 new page, 9 delete, 10 earlier, 11 later, 12 paper, 13 export.
void Notes::draw_glyph(Canvas& c, int which, int cx, int cy, Rgb ink) const {
    const double t = 2.4;
    auto ln = [&](double x0, double y0, double x1, double y1, double w = 2.4) {
        kit::line(c, cx + x0, cy + y0, cx + x1, cy + y1, w, ink);
    };
    auto arc = [&](double r, double a0, double a1, double w = 2.4) {
        const int n = 14;
        for (int i = 0; i < n; i++) {
            const double u = a0 + (a1 - a0) * i / n, v = a0 + (a1 - a0) * (i + 1) / n;
            ln(r * std::cos(u), r * std::sin(u), r * std::cos(v), r * std::sin(v), w);
        }
    };
    switch (which) {
    case 0: // a pen: a slim barrel and its nib
        ln(-9, 9, 7, -7, 4.2);
        ln(-9, 9, -12, 12, 2);
        ln(7, -7, 10, -10, 4.2);
        break;
    case 1: // a marker: a fat barrel, a chisel tip, a highlighted streak
        ln(-6, 6, 7, -7, 8);
        ln(-8, 8, -11, 11, 4);
        kit::line(c, cx - 14, cy + 14, cx - 2, cy + 14, 4, ink, 120);
        break;
    case 2: // an eraser: a tilted block with its band
        ln(-10, 4, 2, -8, t);
        ln(2, -8, 10, 0, t);
        ln(10, 0, -2, 12, t);
        ln(-2, 12, -10, 4, t);
        ln(-4, -2, 4, 6, t);
        ln(-12, 13, 12, 13, 1.6);
        break;
    case 3: // text
        ln(-9, -9, 9, -9, 3);
        ln(0, -9, 0, 10, 3);
        ln(-4, 10, 4, 10, 2.4);
        break;
    case 4: // undo: an arrow curling back to the left
        arc(8, -M_PI * .95, M_PI * .55);
        ln(-8, -1, -12, -7);
        ln(-8, -1, -2, -4);
        break;
    case 5: // redo
        arc(8, M_PI * .45, M_PI * 1.95);
        ln(8, -1, 12, -7);
        ln(8, -1, 2, -4);
        break;
    case 6: // next line: a return arrow
        ln(10, -10, 10, 4);
        ln(10, 4, -10, 4);
        ln(-10, 4, -4, -2);
        ln(-10, 4, -4, 10);
        break;
    case 7: // the notebook: two pages
        c.rounded_rect(cx - 7, cy - 12, 18, 22, 3, ink, 110);
        c.rounded_rect(cx - 11, cy - 8, 18, 22, 3, ink);
        break;
    case 8: // new page
        c.rounded_rect(cx - 11, cy - 14, 22, 28, 4, ink);
        kit::line(c, cx - 5, cy, cx + 5, cy, 2.6, play::mix(ink, look().panel, 220));
        kit::line(c, cx, cy - 5, cx, cy + 5, 2.6, play::mix(ink, look().panel, 220));
        break;
    case 9: // delete: a bin
        ln(-10, -8, 10, -8);
        ln(-4, -12, 4, -12);
        ln(-7, -8, -5, 12);
        ln(7, -8, 5, 12);
        ln(-5, 12, 5, 12);
        break;
    case 10: // earlier
        ln(6, -10, -4, 0, 3);
        ln(-4, 0, 6, 10, 3);
        break;
    case 11: // later
        ln(-6, -10, 4, 0, 3);
        ln(4, 0, -6, 10, 3);
        break;
    case 12: // paper: ruled lines
        for (int i = -1; i <= 1; i++) {
            ln(-11, i * 8, 11, i * 8);
        }
        ln(-6, -13, -6, 13, 1.6);
        break;
    case 13: // export: a tray with an arrow up out of it
        ln(0, 6, 0, -12);
        ln(0, -12, -6, -6);
        ln(0, -12, 6, -6);
        ln(-11, 2, -11, 12);
        ln(-11, 12, 11, 12);
        ln(11, 12, 11, 2);
        break;
    default:
        break;
    }
}

// ---------------------------------------------------------------------------------------------------------------

// A folder as the Files app shows it: "Files › Card › userdata › apps › notes › exports" on the handheld (Files'
// Card place is /data), the plain path elsewhere.
std::string place_name(const std::string& path) {
    const std::string card = "/data/";
    if (path.rfind(card, 0) != 0) {
        return path;
    }
    std::string out = kit::tr("Files") + " › " + kit::tr("Card");
    std::string rest = path.substr(card.size());
    for (size_t at = 0; at <= rest.size();) {
        const size_t slash = rest.find('/', at);
        const std::string part = rest.substr(at, slash == std::string::npos ? std::string::npos : slash - at);
        if (!part.empty()) {
            out += " › " + part;
        }
        if (slash == std::string::npos) {
            break;
        }
        at = slash + 1;
    }
    return out;
}

int dump() {
    Notes app;
    app.data = data_folder();
    kit::Store s;
    if (!s.read((fs::path(app.data) / "state.ini").string())) {
        std::printf("no state\n");
        return 1;
    }
    // load() without the kit: no window, no look (nothing here draws).
    std::vector<Page> pages;
    for (const auto& id : s.list("pages")) {
        std::string body;
        Page p;
        p.id = id;
        if (notes::read_file((fs::path(app.data) / "pages" / (id + ".txt")).string(), body) && notes::parse(body, p)) {
            pages.push_back(std::move(p));
        }
    }
    std::printf("pages: %zu\ncurrent: %ld\n", pages.size(), s.integer("page", 0) + 1);
    for (size_t i = 0; i < pages.size(); i++) {
        const Page& p = pages[i];
        size_t points = 0;
        for (const auto& it : p.items) {
            points += it.pts.size();
        }
        std::printf("page %zu %s %s strokes=%d texts=%d points=%zu\n", i + 1, p.id.c_str(), notes::paper_name(p.paper),
                    p.strokes(), p.texts(), points);
        for (const auto& it : p.items) {
            if (it.kind == 't') {
                std::printf("  text: %s\n", notes::escape_text(it.text).c_str());
            } else {
                float x0, y0, x1, y1;
                it.bounds(x0, y0, x1, y1, [](const std::string&) { return 0; });
                std::printf("  stroke %c colour=%d points=%zu box=%d,%d-%d,%d\n", it.tool, it.colour, it.pts.size(),
                            int(x0), int(y0), int(x1), int(y1));
            }
        }
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    std::vector<char*> args;
    Notes app;
    app.data = data_folder();
    for (int i = 0; i < argc; i++) {
        const std::string a = argv[i];
        if (a == "--dump") {
            return dump();
        }
        args.push_back(argv[i]);
    }
    kit::Options options;
    options.title = "Notes";
    options.id = "notes";
    return kit::run(app, options, int(args.size()), args.data());
}
