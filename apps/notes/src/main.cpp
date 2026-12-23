// SPDX-License-Identifier: GPL-3.0-or-later
// Notes for RG DS Core: plain notes, the way a phone or a Mac keeps them.
//
// The top panel is the note itself, a clean page: its title, its text, checklists you can tick with a finger (on
// the RG DS's touch top panel). The bottom panel is the list of notes (pinned first, then the newest), and while
// you write it is the keyboard with a small toolbar: Done, Checklist and caret arrows. What you type appears on the
// page above, as on a laptop. Everything is saved as you go; an empty note is dropped when you leave it.
//
//   List:  D-pad choose, A open, Y new note, X options (pin, delete), SELECT pin, B undo a delete (for a while),
//          touch: tap opens, hold for options
//   Write: the launcher's keyboard (B or START leaves), SELECT checklist, L3 ticks the item, L/R and L2/R2 move the
//          caret along and up and down, tap the page above
//
//   notes          the app (rgds-appkit; --frames/--shot/--press/--tap as the kit documents)
//   notes --dump   no window: print the notes in $RGDS_APP_DATA
#include "notebook.hpp"

#include "rgds/appkit.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace kit = rgds::appkit;
using kit::Box;
using kit::Button;
using kit::Canvas;
using kit::Rgb;
using kit::Screen;
using notes::Note;

namespace {

// ---- layout (640 x 480 on each panel) ----------------------------------------------------------------------------
// Top: the page.
constexpr int page_top = 56;          // the first row's top on the panel
constexpr int page_bottom_list = 440; // the page's last visible row while the list shows (hints below)
constexpr int page_bottom_edit = 476;
// Bottom, the list.
constexpr int list_top = 76, list_bottom = 436, row_h = 64, header_h = 34;
const Box new_box{564, 12, 60, 52}, undo_box{100, 368, 440, 56}; // Undo: over the list for a while after a delete
constexpr uint32_t undo_ms = 8000;
// Bottom, the options sheet.
const Box sheet_box{120, 92, 400, 300};

// Bottom, writing: the toolbar above the keyboard (its keys start at 186).
const Box done_box{16, 100, 124, 56}, check_box{152, 100, 176, 56}, tick_box{336, 100, 156, 56};

Box arrow_box(int i) { // up, down (the keyboard has its own left and right)
    return {500 + i * 64, 100, 58, 56};
}

const Rgb danger{226, 78, 72};

std::string env_data_folder() {
    if (const char* d = std::getenv("RGDS_APP_DATA"); d && *d) {
        return d;
    }
    const char* home = std::getenv("HOME");
    return (fs::path(home ? home : ".") / ".rgds-apps" / "notes").string();
}

bool read_note(const fs::path& path, Note& n) {
    std::string body;
    return notes::read_file(path.string(), body) && notes::parse(body, n);
}

// A plain text file copied into the folder (from a computer): a note as old as the file. Its own header is written at
// the next save, the file as it came staying beside it as .bak.
bool read_plain(const fs::path& path, Note& n) {
    std::string body;
    if (!notes::read_file(path.string(), body) || !notes::from_plain(body, n)) {
        return false;
    }
    std::error_code ec;
    const auto when = fs::last_write_time(path, ec);
    n.created = n.modified = std::time(nullptr);
    if (!ec) {
        n.created = n.modified =
            std::chrono::duration_cast<std::chrono::seconds>(
                (when - fs::file_time_type::clock::now() + std::chrono::system_clock::now()).time_since_epoch())
                .count();
    }
    return true;
}

// A name beside `path` that holds no file yet (an older .bad is never replaced).
fs::path free_name(const fs::path& path, const std::string& suffix) {
    std::error_code ec;
    for (int k = 0;; k++) {
        fs::path p = path;
        p += k ? "." + std::to_string(k) + suffix : suffix;
        if (!fs::exists(p, ec)) {
            return p;
        }
    }
}

// `tidy` false (--dump): nothing on the card is renamed or written.
std::vector<Note> read_notes(const std::string& data, std::string* set_aside, bool tidy = true) {
    std::vector<Note> out;
    std::error_code ec;
    const fs::path dir = fs::path(data) / "notes";
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        const std::string name = e.path().filename().string();
        if (name[0] == '.') {
            continue; // ._n1.txt: what a Mac leaves beside every file it copies
        }
        const bool bak = name.size() > 8 && name.compare(name.size() - 8, 8, ".txt.bak") == 0;
        if (e.path().extension() != ".txt" && !bak) {
            continue;
        }
        const fs::path main = bak ? dir / name.substr(0, name.size() - 4) : e.path();
        const fs::path backup = fs::path(main.string() + ".bak");
        if (bak && fs::exists(main, ec)) {
            continue; // read with its note below
        }
        Note n;
        n.id = main.stem().string();
        if (!bak && read_note(main, n)) {
            out.push_back(std::move(n));
            continue;
        }
        if (!bak && read_plain(main, n)) {
            n.dirty = tidy;
            out.push_back(std::move(n));
            continue;
        }
        // A power cut between kit::write_durably's two renames leaves only the .bak; an empty or damaged note
        // file has its previous copy there too. Read from it, and written back at the next save.
        n = Note{};
        n.id = main.stem().string();
        const bool recovered = fs::is_regular_file(backup, ec) && read_note(backup, n);
        if (!bak) {
            // Not a note this app can read: kept beside the others under another name, never overwritten.
            std::error_code size_ec;
            if (tidy && !(recovered && fs::file_size(main, size_ec) == 0)) {
                const fs::path aside = free_name(main, ".bad");
                fs::rename(main, aside, ec);
                if (set_aside && !recovered) {
                    *set_aside = aside.filename().string();
                }
            }
        }
        if (recovered) {
            n.dirty = tidy;
            out.push_back(std::move(n));
        }
    }
    return out;
}

// Notes 1.0 kept a notebook of handwritten and typed pages in pages/<id>.txt ("notes-page 1"). Each page's typed
// text becomes a note, its blocks top to bottom; the folder is then renamed pages-1.0 (handwriting kept on the
// card, never shown again). Returns how many notes were made.
int import_pages(const std::string& data, std::vector<Note>& into) {
    std::error_code ec;
    const fs::path dir = fs::path(data) / "pages";
    if (!fs::is_directory(dir, ec)) {
        return 0;
    }
    std::vector<fs::path> files;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        if (e.path().extension() == ".txt") {
            files.push_back(e.path());
        }
    }
    std::sort(files.begin(), files.end());
    fs::create_directories(fs::path(data) / "notes", ec);
    int made = 0;
    bool all_written = true;
    for (const auto& f : files) {
        std::string body;
        if (!notes::read_file(f.string(), body) || body.rfind("notes-page ", 0) != 0) {
            continue;
        }

        struct Block {
            int y, x;
            std::string text;
        };

        std::vector<Block> blocks;
        for (size_t at = 0; at < body.size();) {
            const size_t end = notes::line_end(body, at);
            std::string line = body.substr(at, end - at);
            at = end + 1;
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            int colour = 0, x = 0, y = 0, n = 0;
            if (line.rfind("t ", 0) != 0 || std::sscanf(line.c_str() + 2, "%d %d %d %n", &colour, &x, &y, &n) < 3) {
                continue;
            }
            std::string text;
            const std::string raw = line.substr(2 + size_t(n));
            for (size_t i = 0; i < raw.size(); i++) {
                if (raw[i] == '\\' && i + 1 < raw.size()) {
                    text += raw[i + 1] == 'n' ? '\n' : raw[i + 1];
                    i++;
                } else {
                    text += raw[i];
                }
            }
            blocks.push_back({y, x, std::move(text)});
        }
        std::stable_sort(blocks.begin(), blocks.end(),
                         [](const Block& a, const Block& b) { return a.y != b.y ? a.y < b.y : a.x < b.x; });
        Note note;
        for (const auto& b : blocks) {
            note.text += (note.text.empty() ? "" : "\n") + b.text;
        }
        if (notes::blank(note.text)) {
            continue; // handwriting only
        }
        note.id = "p" + f.stem().string();
        const fs::path to = fs::path(data) / "notes" / (note.id + ".txt");
        if (fs::exists(to, ec)) {
            continue; // made by an earlier run that stopped before the rename
        }
        const auto when = fs::last_write_time(f, ec);
        const long long t =
            ec ? std::time(nullptr)
               : std::chrono::duration_cast<std::chrono::seconds>(
                     (when - fs::file_time_type::clock::now() + std::chrono::system_clock::now()).time_since_epoch())
                     .count();
        note.created = note.modified = t;
        if (kit::write_durably(to.string(), notes::serialise(note))) {
            into.push_back(std::move(note));
            made++;
        } else {
            all_written = false;
        }
    }
    if (all_written) {
        fs::rename(dir, free_name(fs::path(data) / "pages-1.0", ""), ec);
    }
    return made;
}

void sort_notes(std::vector<Note>& v) {
    std::stable_sort(v.begin(), v.end(), [](const Note& a, const Note& b) {
        if (a.pinned != b.pinned) {
            return a.pinned;
        }
        if (a.modified != b.modified) {
            return a.modified > b.modified;
        }
        return a.id > b.id;
    });
}

class NotesApp : public kit::App {
    Box sheet_button(int i) const {
        const int y = sheet_box.y + 74 + i * 70;
        return world_box({144, y, 352, 56}, {160 + (i == 1 ? -10 : 10), y, 320, 56}, {132, y - 3, 376, 62});
    }

public:
    void load(const kit::Store& s) override {
        data_ = data_dir();
        notes_ = read_notes(data_, &set_aside_);
        import_pages(data_, notes_);
        sort_notes(notes_);
        select_id(s.get("selected"));
        list_follow(false);
        if (std::any_of(notes_.begin(), notes_.end(), [](const Note& n) { return n.dirty; })) {
            save_soon(); // text files that became notes, a copy read after a power cut
        }
    }

    void save(kit::Store& s) const override {
        bool failed = false;
        std::error_code ec;
        fs::create_directories(fs::path(data_) / "notes", ec);
        for (const auto& n : notes_) {
            if (!n.dirty) {
                continue;
            }
            // A note with nothing written in is not written (Home while a new note is still empty). A note that
            // was cleared keeps its last file until it is left, when drop_blank puts it in the trash.
            if (notes::blank(n.text)) {
                n.dirty = false;
            } else if (kit::write_durably(note_path(n.id), notes::serialise(n))) {
                n.dirty = false;
            } else {
                failed = true;
            }
        }
        // Said, and tried again, in update().
        save_failed_ = failed;
        told_failed_ = told_failed_ && failed;
        if (!notes_.empty()) {
            s.set("selected", notes_[size_t(sel_)].id);
        }
    }

    void update(const kit::Input& in, double dt) override;
    void draw_top(Canvas& c) override;
    void draw_bottom(Canvas& c) override;

private:
    enum class Mode {
        List,
        Write,
        Sheet
    };

    std::string data_;
    std::vector<Note> notes_;
    int sel_ = 0;
    Mode mode_ = Mode::List;
    bool show_focus_ = false;
    std::string set_aside_;
    // A note's file could not be written (a full card, a card locked): save() finds out, update() says so once and
    // tries again.
    mutable bool save_failed_ = false, told_failed_ = false;
    uint32_t save_again_ = 0;

    // The note deleted last, for Undo: as it was, and its file in trash/.
    struct Deleted {
        bool there = false;
        Note note;
        std::string file;
        uint32_t until = 0;
    } deleted_;

    // ---- notes -----------------------------------------------------------------------------------------------
    std::string note_path(const std::string& id) const { return (fs::path(data_) / "notes" / (id + ".txt")).string(); }

    Note* current() { return notes_.empty() ? nullptr : &notes_[size_t(sel_)]; }

    const Note* current() const { return notes_.empty() ? nullptr : &notes_[size_t(sel_)]; }

    void select_id(const std::string& id, bool to_top = true) {
        sel_ = 0;
        for (size_t i = 0; i < notes_.size(); i++) {
            if (notes_[i].id == id) {
                sel_ = int(i);
            }
        }
        page_changed(to_top);
    }

    // The list in order again; the same note stays chosen, and its page where it was.
    void resort() {
        const std::string id = current() ? current()->id : "";
        sort_notes(notes_);
        select_id(id, false);
        list_follow(false);
    }

    // A note's file and the previous copy kit::write_durably keeps beside it.
    void remove_files(const std::string& id) const {
        std::error_code ec;
        fs::remove(note_path(id), ec);
        fs::remove(note_path(id) + ".bak", ec);
    }

    void touched(Note& n) {
        n.modified = std::time(nullptr);
        n.dirty = true;
        lay_rev_++;
        save_soon();
    }

    std::string new_id() const {
        const long long t = std::time(nullptr);
        for (int k = 0;; k++) {
            const std::string id = "n" + std::to_string(t) + (k ? "-" + std::to_string(k) : "");
            std::error_code ec;
            const bool taken = std::any_of(notes_.begin(), notes_.end(), [&](const Note& n) { return n.id == id; });
            if (!taken && !fs::exists(note_path(id), ec)) {
                return id;
            }
        }
    }

    void new_note() {
        Note n;
        n.id = new_id();
        n.created = n.modified = std::time(nullptr);
        n.dirty = true;
        // At the top of the unpinned ones.
        const auto at = std::find_if(notes_.begin(), notes_.end(), [](const Note& o) { return !o.pinned; });
        sel_ = int(notes_.insert(at, std::move(n)) - notes_.begin());
        page_changed(true);
        list_follow(false);
        open_writer(0);
    }

    // Moves the note's file to trash/ (kept, so a slip of the finger is never the end of a note).
    bool delete_note(int i) {
        if (i < 0 || i >= int(notes_.size())) {
            return false;
        }
        const Note& n = notes_[size_t(i)];
        deleted_ = {};
        // The trash copy is the note as it is now, edits not yet saved included.
        if (!notes::blank(n.text)) {
            std::error_code ec;
            const fs::path trash = fs::path(data_) / "trash";
            fs::create_directories(trash, ec);
            const fs::path to = trash / (n.id + "-" + std::to_string(std::time(nullptr)) + ".txt");
            if (!kit::write_durably(to.string(), notes::serialise(n))) {
                haptic(Haptic::Error);
                toast(tr("Could not delete the note"), 3);
                return false;
            }
            fs::remove(to.string() + ".bak", ec);
            deleted_ = {true, n, to.string(), now() + undo_ms};
            wake_in(int(undo_ms) + 5);
        }
        remove_files(n.id);
        notes_.erase(notes_.begin() + i);
        sel_ = std::clamp(sel_, 0, std::max(0, int(notes_.size()) - 1));
        page_changed(true);
        list_follow(false);
        save_soon();
        return true;
    }

    // Puts the note deleted last back where it was; its trash copy goes once its own file is written.
    void undo_delete() {
        if (!deleted_.there) {
            return;
        }
        Note n = std::move(deleted_.note);
        const std::string file = deleted_.file, id = n.id;
        deleted_ = {};
        std::error_code ec;
        n.dirty = !kit::write_durably(note_path(id), notes::serialise(n));
        if (!n.dirty) {
            fs::remove(file, ec);
        }
        notes_.push_back(std::move(n));
        sort_notes(notes_);
        select_id(id);
        list_follow(false);
        haptic(Haptic::On);
        save_soon();
        redraw();
    }

    // Leaves a note with nothing written in: one never saved just goes; one that had text (cleared by hand) goes
    // to trash/ as it last was, like Delete.
    void drop_blank(int i) {
        const std::string id = notes_[size_t(i)].id;
        std::error_code ec;
        for (const auto& from : {note_path(id), note_path(id) + ".bak"}) {
            Note old;
            if (fs::is_regular_file(from, ec) && read_note(from, old) && !notes::blank(old.text)) {
                const fs::path trash = fs::path(data_) / "trash";
                fs::create_directories(trash, ec);
                fs::rename(from, trash / (id + "-" + std::to_string(std::time(nullptr)) + ".txt"), ec);
                break;
            }
        }
        remove_files(id);
        notes_.erase(notes_.begin() + i);
        sel_ = std::clamp(sel_, 0, std::max(0, int(notes_.size()) - 1));
        page_changed(true);
    }

    void toggle_pin() {
        Note* n = current();
        if (!n) {
            return;
        }
        n->pinned = !n->pinned;
        n->dirty = true;
        haptic(n->pinned ? Haptic::Favourite : Haptic::Unfavourite);
        toast(tr(n->pinned ? "Pinned" : "Unpinned"), 0);
        save_soon();
        resort();
        redraw();
    }

    // ---- the page (top panel) ----------------------------------------------------------------------------------
    notes::Layout lay_;
    int lay_rev_ = 0, lay_built_ = -1;
    std::string lay_id_;
    double scroll_ = 0, scroll_to_ = 0;
    bool top_drag_ = false;
    double top_drag_from_ = 0;

    const std::string& page_text() const {
        static const std::string none;
        return current() ? current()->text : none;
    }

    int measure(const std::string& s, int size) const { return font().measure(s, size); }

    const notes::Layout& layout() {
        const std::string id = current() ? current()->id : "";
        if (lay_built_ != lay_rev_ || lay_id_ != id) {
            lay_ = notes::lay_out(page_text(), [this](const std::string& s, int size) { return measure(s, size); });
            lay_built_ = lay_rev_, lay_id_ = id;
        }
        return lay_;
    }

    int page_visible() const { return (mode_ == Mode::Write ? page_bottom_edit : page_bottom_list) - page_top; }

    double scroll_max() { return std::max(0, layout().height - page_visible() + 24); }

    void page_changed(bool to_top) {
        lay_rev_++;
        if (to_top) {
            scroll_ = scroll_to_ = 0;
        }
        redraw(Screen::Top);
    }

    // Scrolls the page so the caret shows.
    void follow_caret() {
        const auto& l = layout();
        if (l.rows.empty()) {
            return;
        }
        const auto& r = l.rows[size_t(notes::caret_row(l, size_t(kb_.cursor)))];
        double to = scroll_to_;
        if (r.y - to < 12) {
            to = r.y - 12;
        }
        if (r.y + r.h - to > page_visible() - 12) {
            to = r.y + r.h - page_visible() + 12;
        }
        scroll_to_ = std::clamp(to, 0.0, std::max(scroll_max(), to));
        if (!animations()) {
            scroll_ = scroll_to_;
        }
    }

    // A tap on the page at (x, y) on the top panel: ticks a box, or (writing, or with `open`) puts the caret there.
    void page_tap(int x, int y, bool open) {
        Note* n = current();
        if (!n) {
            if (open) {
                new_note();
            }
            return;
        }
        const auto& l = layout();
        const double py = y - page_top + scroll_;
        const notes::Row* row = nullptr;
        for (const auto& r : l.rows) {
            if (py >= r.y) {
                row = &r;
            }
        }
        if (row && row->check >= 0 && row->first && py < row->y + row->h && x < row->x - 4 && x > row->x - 48) {
            toggle_tick(row->line);
            return;
        }
        if (!open && mode_ != Mode::Write) {
            return;
        }
        size_t pos = n->text.size();
        if (row && py < l.height) {
            pos =
                notes::byte_at_x(n->text, *row, x, [this](const std::string& s, int size) { return measure(s, size); });
        }
        if (mode_ != Mode::Write) {
            open_writer(int(pos));
        } else {
            kb_.cursor = int(pos);
            tidy_caret(0);
            follow_caret();
            haptic(Haptic::Tick);
            redraw();
        }
    }

    void toggle_tick(size_t line) {
        Note* n = current();
        const int c = notes::check_at(n->text, line);
        if (c < 0) {
            return;
        }
        n->text[line + 1] = c ? ' ' : 'x';
        if (mode_ == Mode::Write) {
            kb_.text = n->text;
        }
        touched(*n);
        haptic(c ? Haptic::Off : Haptic::On);
        redraw();
    }

    // ---- writing (bottom panel: the keyboard) ------------------------------------------------------------------
    kit::Keyboard kb_;
    double press_[5] = {}; // done, checklist, up, down, tick

    // The checklist item the caret is on: -1 none, 0 open, 1 ticked.
    int caret_check() const {
        return notes::check_at(kb_.text, notes::line_begin(kb_.text, size_t(std::max(0, kb_.cursor))));
    }

    // Ticks that item, for the pad and for a handheld whose upper panel takes no touch.
    void tick_caret() {
        if (caret_check() < 0) {
            haptic(Haptic::Edge);
        } else {
            toggle_tick(notes::line_begin(kb_.text, size_t(kb_.cursor)));
        }
    }

    void open_writer(int cursor) {
        Note* n = current();
        if (!n) {
            return;
        }
        kb_ = kit::Keyboard{};
        kb_.multiline = true;
        kb_.text = n->text;
        kb_.cursor = std::clamp(cursor, 0, int(n->text.size()));
        mode_ = Mode::Write;
        text_input(true);
        tidy_caret(0);
        follow_caret();
        haptic(Haptic::Open);
        redraw();
    }

    void close_writer() {
        text_input(false);
        mode_ = Mode::List;
        haptic(Haptic::Back);
        if (current() && notes::blank(current()->text)) {
            drop_blank(sel_);
        } else {
            resort();
        }
        scroll_to_ = std::min(scroll_to_, scroll_max());
        redraw();
    }

    // The caret never sits inside a checklist mark; `dir` is how it last moved (-1 left, 1 right, 0 placed).
    void tidy_caret(int dir) {
        const std::string& t = kb_.text;
        const size_t pos = size_t(std::clamp(kb_.cursor, 0, int(t.size())));
        const size_t b = notes::line_begin(t, pos);
        if (notes::check_at(t, b) >= 0 && pos < b + notes::marker_len) {
            kb_.cursor = int(dir < 0 && b > 0 && pos < b + notes::marker_len ? b - 1 : b + notes::marker_len);
        }
    }

    // After the keyboard typed: checklists continue on Enter, end on Enter in an empty item, and Backspace at an
    // item's start takes its box away.
    void typed(const std::string& before, int before_cursor) {
        std::string& t = kb_.text;
        const size_t at = size_t(before_cursor);
        if (t.size() == before.size() + 1 && at < t.size() && t[at] == '\n' && kb_.cursor == before_cursor + 1) {
            const size_t b = notes::line_begin(before, at);
            if (notes::check_at(before, b) >= 0) {
                const size_t e = notes::line_end(before, at);
                if (notes::trim(before.substr(b + notes::marker_len, e - b - notes::marker_len)).empty()) {
                    t = before; // Enter in an empty item: the list ends here
                    t.erase(b, notes::marker_len);
                    kb_.cursor = int(b);
                } else {
                    t.insert(at + 1, "[ ] ");
                    kb_.cursor += int(notes::marker_len);
                }
            }
        } else if (t.size() + 1 == before.size() && kb_.cursor + 1 == before_cursor) {
            const size_t b = notes::line_begin(before, at);
            if (notes::check_at(before, b) >= 0 && at == b + notes::marker_len) {
                t = before; // Backspace at an item's start: the box goes
                t.erase(b, notes::marker_len);
                kb_.cursor = int(b);
            }
        } else if (t.size() + 1 == before.size() && kb_.cursor == before_cursor && before[at] == '\n' &&
                   at > notes::line_begin(before, at) && notes::check_at(t, at) >= 0) {
            t.erase(at, notes::marker_len); // Delete at a line's end: the item that joins it leaves its box
        }
        tidy_caret(0);
        Note& n = *current();
        n.text = t;
        touched(n);
        follow_caret();
    }

    void toggle_checklist() {
        std::string& t = kb_.text;
        const size_t b = notes::line_begin(t, size_t(kb_.cursor));
        if (notes::check_at(t, b) >= 0) {
            t.erase(b, notes::marker_len);
            kb_.cursor = std::max(int(b), kb_.cursor - int(notes::marker_len));
            haptic(Haptic::Off);
        } else {
            t.insert(b, "[ ] ");
            kb_.cursor += int(notes::marker_len);
            haptic(Haptic::On);
        }
        current()->text = t;
        touched(*current());
        follow_caret();
        redraw();
    }

    // The caret a row up or down, keeping its place across.
    void caret_vertical(int dir) {
        const auto& l = layout();
        if (l.rows.empty()) {
            return;
        }
        const int r = notes::caret_row(l, size_t(kb_.cursor));
        const int to = r + dir;
        if (to < 0 || to >= int(l.rows.size())) {
            kb_.cursor = dir < 0 ? 0 : int(kb_.text.size());
            tidy_caret(0);
            haptic(Haptic::Edge);
        } else {
            const auto& row = l.rows[size_t(r)];
            const size_t from = std::max(size_t(kb_.cursor), row.begin);
            const double x = row.x + measure(kb_.text.substr(row.begin, from - row.begin), row.size);
            kb_.cursor = int(notes::byte_at_x(kb_.text, l.rows[size_t(to)], x,
                                              [this](const std::string& s, int size) { return measure(s, size); }));
            haptic(Haptic::Tick);
        }
        follow_caret();
        redraw();
    }

    void write_input(const kit::Input& in);

    // ---- the list (bottom panel) -------------------------------------------------------------------------------
    kit::Scroller list_;
    bool list_touch_ = false, held_ = false;
    int press_row_ = -1;
    uint32_t press_ms_ = 0;
    double new_press_ = 0;

    struct Entry {
        int note = -1; // -1: a section heading
        std::string heading;
        int y = 0, h = 0; // in the list, from its top
    };

    std::vector<Entry> entries() const {
        std::vector<Entry> out;
        const bool any_pinned = !notes_.empty() && notes_[0].pinned;
        int y = 0;
        for (size_t i = 0; i < notes_.size(); i++) {
            if (any_pinned && (i == 0 || notes_[i].pinned != notes_[i - 1].pinned)) {
                out.push_back({-1, notes_[i].pinned ? "Pinned" : "Notes", y, header_h});
                y += header_h;
            }
            out.push_back({int(i), "", y, row_h});
            y += row_h;
        }
        return out;
    }

    int list_height() const {
        const auto e = entries();
        return e.empty() ? 0 : e.back().y + e.back().h;
    }

    void list_follow(bool glide) {
        const int view = list_bottom - list_top;
        list_.max = std::max(0, list_height() - view + 8);
        const auto all = entries();
        for (size_t i = 0; i < all.size(); i++) {
            if (all[i].note != sel_) {
                continue;
            }
            // A section heading right above comes into view with its first note.
            const int top = i > 0 && all[i - 1].note < 0 ? all[i - 1].y : all[i].y;
            int to = list_.scroll;
            if (top < to) {
                to = top;
            }
            if (all[i].y + all[i].h > to + view) {
                to = all[i].y + all[i].h - view + 8;
            }
            to = std::clamp(to, 0, list_.max);
            if (glide) {
                list_.to(to, now(), animations());
            } else {
                list_.stop();
                list_.scroll = to;
            }
        }
    }

    Box row_box(const Entry& e, double offset) const {
        return {12, list_top + e.y - int(std::lround(offset)), 616, e.h};
    }

    int row_at(int x, int y) const {
        for (const auto& e : entries()) {
            if (e.note >= 0 && row_box(e, list_.offset()).contains(x, y) && y >= list_top && y < list_bottom) {
                return e.note;
            }
        }
        return -1;
    }

    void choose(int i) {
        if (i == sel_ || i < 0 || i >= int(notes_.size())) {
            return;
        }
        sel_ = i;
        page_changed(true);
        haptic(Haptic::Tick);
        save_soon();
        redraw();
    }

    void list_input(const kit::Input& in);

    // ---- the options sheet ---------------------------------------------------------------------------------------
    int sheet_focus_ = 0;

    void open_sheet() {
        if (!current()) {
            return;
        }
        mode_ = Mode::Sheet;
        sheet_focus_ = 0;
        haptic(Haptic::Hold);
        redraw(Screen::Bottom);
    }

    void sheet_action(int i) {
        mode_ = Mode::List;
        if (i == 0) {
            toggle_pin();
        } else if (i == 1) {
            if (delete_note(sel_)) {
                haptic(Haptic::Back);
                if (!deleted_.there) {
                    toast(tr("Note deleted"), 0); // else the bar with Undo says it
                }
            }
        } else {
            haptic(Haptic::Back);
        }
        redraw();
    }

    void sheet_input(const kit::Input& in);

    // ---- words ---------------------------------------------------------------------------------------------------
    std::string time_text(const std::tm& t) const {
        char buf[32];
        if (look().twelve_hour) {
            std::snprintf(buf, sizeof buf, "%d:%02d %s", t.tm_hour % 12 ? t.tm_hour % 12 : 12, t.tm_min,
                          t.tm_hour < 12 ? "AM" : "PM");
        } else {
            std::snprintf(buf, sizeof buf, "%02d:%02d", t.tm_hour, t.tm_min);
        }
        return buf;
    }

    static long local_day(std::time_t t) {
        std::tm l{};
        localtime_r(&t, &l);
        return long(l.tm_year) * 400 + l.tm_yday;
    }

    std::string month_day(const std::tm& l, bool year) const {
        static const std::array<const char*, 12> months = {"January",   "February", "March",    "April",
                                                           "May",       "June",     "July",     "August",
                                                           "September", "October",  "November", "December"};
        return notes::day_text(language(), l.tm_mday, l.tm_mon, tr(months[size_t(l.tm_mon)]),
                               year ? l.tm_year + 1900 : 0);
    }

    // In the list: the time today, Yesterday, a weekday this week, else the date.
    std::string short_date(long long when) const {
        static const std::array<const char*, 7> weekdays = {"Sunday",   "Monday", "Tuesday", "Wednesday",
                                                            "Thursday", "Friday", "Saturday"};
        const std::time_t now_t = std::time(nullptr), t = std::time_t(when);
        std::tm l{}, n{};
        localtime_r(&t, &l);
        localtime_r(&now_t, &n);
        const long d = local_day(now_t) - local_day(t);
        if (d == 0) {
            return time_text(l);
        }
        if (d == 1) {
            return tr("Yesterday");
        }
        if (d > 1 && d < 7) {
            return tr(weekdays[size_t(l.tm_wday)]);
        }
        return month_day(l, l.tm_year != n.tm_year);
    }

    // Over the page: the whole date and the time.
    std::string long_date(long long when) const {
        const std::time_t t = std::time_t(when);
        std::tm l{};
        localtime_r(&t, &l);
        return month_day(l, true) + ", " + time_text(l);
    }

    std::string tr_(const std::string& s, const std::string& a) const {
        std::string out = tr(s);
        if (const size_t at = out.find("{0}"); at != std::string::npos) {
            out.replace(at, 3, a);
        }
        return out;
    }

    // ---- drawing ---------------------------------------------------------------------------------------------------
    void draw_page(Canvas& c);
    void draw_list(Canvas& c);
    void draw_sheet(Canvas& c);
    void draw_writer(Canvas& c);
    void draw_tool(Canvas& c, const Box& b, double press, bool accent, int glyph, const std::string& label);
};

// ---------------------------------------------------------------------------------------------------------------
// Input.

void NotesApp::update(const kit::Input& in, double dt) {
    if (in.buttons_used && !show_focus_) {
        show_focus_ = true;
        redraw(Screen::Bottom);
    }
    if (in.touch.began && show_focus_) {
        show_focus_ = false;
        redraw(Screen::Bottom);
    }
    if (!set_aside_.empty()) {
        toast(tr_("A note could not be read; its file was kept as {0}", set_aside_), 2);
        set_aside_.clear();
    }
    if (save_failed_) {
        save_failed_ = false;
        save_again_ = std::max<uint32_t>(1, now() + 10000);
        if (!told_failed_) {
            told_failed_ = true;
            toast(tr("Could not save"), 3);
        }
    }
    if (save_again_) {
        if (const int left = int(int32_t(save_again_ - now())); left > 0) {
            wake_in(left);
        } else {
            save_again_ = 0;
            save_soon();
        }
    }
    if (deleted_.there) {
        if (const int left = int(int32_t(deleted_.until - now())); left > 0) {
            wake_in(left);
        } else {
            deleted_ = {};
            redraw(Screen::Bottom);
        }
    }

    // The page above: a finger scrolls it, a tap ticks a box or puts the caret there.
    const auto& tt = in.top_touch;
    if (tt.began) {
        top_drag_ = false;
        top_drag_from_ = scroll_to_;
    }
    if (tt.down && tt.moved) {
        top_drag_ = true;
        scroll_to_ = scroll_ = std::clamp(top_drag_from_ - (tt.y - tt.start_y), 0.0, scroll_max());
        redraw(Screen::Top);
    }
    if (tt.tap() && mode_ != Mode::Sheet) {
        page_tap(tt.x, tt.y, mode_ == Mode::List);
    }

    switch (mode_) {
    case Mode::List:
        list_input(in);
        break;
    case Mode::Write:
        write_input(in);
        break;
    case Mode::Sheet:
        sheet_input(in);
        break;
    }

    if (std::abs(scroll_ - scroll_to_) > .5) {
        kit::approach(scroll_, scroll_to_, dt, .06);
        animate();
        redraw(Screen::Top);
    } else if (scroll_ != scroll_to_) {
        scroll_ = scroll_to_;
        redraw(Screen::Top);
    }
    bool pressing = false;
    for (double& p : press_) {
        if (p > 0) {
            p = std::max(0.0, p - dt * 5);
            pressing = true;
        }
    }
    if (new_press_ > 0) {
        new_press_ = std::max(0.0, new_press_ - dt * 5);
        pressing = true;
    }
    if (pressing) {
        animate();
        redraw(Screen::Bottom);
    }
}

void NotesApp::list_input(const kit::Input& in) {
    const int n = int(notes_.size());
    if (in.pressed(Button::Down) && n) {
        if (sel_ + 1 < n) {
            choose(sel_ + 1);
        } else {
            haptic(Haptic::Edge);
        }
        list_follow(true);
    }
    if (in.pressed(Button::Up) && n) {
        if (sel_ > 0) {
            choose(sel_ - 1);
        } else {
            haptic(Haptic::Edge);
        }
        list_follow(true);
    }
    if (in.pressed(Button::A) && n) {
        open_writer(int(current()->text.size()));
        return;
    }
    if (in.pressed(Button::Y)) {
        new_note();
        return;
    }
    if (in.pressed(Button::X) && n) {
        open_sheet();
        return;
    }
    if (in.pressed(Button::B) && deleted_.there) {
        undo_delete();
        return;
    }
    if (in.pressed(Button::Select) && n) {
        toggle_pin();
    }
    // A shoulder button scrolls the page above.
    if (in.pressed(Button::L) || in.pressed(Button::R)) {
        const double step = page_visible() * .8 * (in.pressed(Button::L) ? -1 : 1);
        const double to = std::clamp(scroll_to_ + step, 0.0, scroll_max());
        haptic(to == scroll_to_ ? Haptic::Edge : Haptic::Tick);
        scroll_to_ = to;
        if (!animations()) {
            scroll_ = to;
        }
    }

    // Touch: the + button, rows (tap opens, hold for options), the list drags and coasts.
    const auto& t = in.touch;
    if (t.began) {
        held_ = false;
        press_row_ = -1;
        list_touch_ = t.start_y >= list_top && t.start_y < list_bottom &&
                      !(deleted_.there && undo_box.contains(t.start_x, t.start_y));
        if (list_touch_) {
            press_row_ = row_at(t.start_x, t.start_y);
            press_ms_ = now();
            if (press_row_ >= 0) {
                wake_in(480);
            }
        }
        if (new_box.contains(t.start_x, t.start_y)) {
            new_press_ = 1;
        }
    }
    if (list_touch_) {
        list_.max = std::max(0, list_height() - (list_bottom - list_top) + 8);
        if (list_.touch(in, now())) {
            press_row_ = -1;
            redraw(Screen::Bottom);
        }
    }
    if (t.down && !t.moved && press_row_ >= 0 && !held_ && now() - press_ms_ >= 460) {
        held_ = true;
        choose(press_row_);
        open_sheet();
        return;
    }
    if (t.tap() && !held_) {
        if (new_box.contains(t.x, t.y)) {
            new_note();
            return;
        }
        if (deleted_.there && undo_box.contains(t.start_x, t.start_y)) {
            undo_delete();
            return;
        }
        if (list_touch_ && press_row_ >= 0 && press_row_ == row_at(t.x, t.y)) {
            choose(press_row_);
            open_writer(int(current()->text.size()));
            return;
        }
    }
    if (t.ended) {
        list_touch_ = false;
    }
    if (list_.step(now())) {
        animate();
        redraw(Screen::Bottom);
    }
}

void NotesApp::sheet_input(const kit::Input& in) {
    if (in.pressed(Button::Down) || in.pressed(Button::Up)) {
        sheet_focus_ = std::clamp(sheet_focus_ + (in.pressed(Button::Down) ? 1 : -1), 0, 2);
        haptic(Haptic::Tick);
        redraw(Screen::Bottom);
    }
    if (in.pressed(Button::A)) {
        return sheet_action(sheet_focus_);
    }
    if (in.pressed(Button::B) || in.pressed(Button::X)) {
        return sheet_action(2);
    }
    const auto& t = in.touch;
    if (t.tap() && !held_) {
        for (int i = 0; i < 3; i++) {
            if (sheet_button(i).contains(t.x, t.y)) {
                return sheet_action(i);
            }
        }
        if (!sheet_box.contains(t.x, t.y)) {
            return sheet_action(2);
        }
    }
    if (t.ended) {
        held_ = false; // the finger that opened the sheet has lifted
    }
}

void NotesApp::write_input(const kit::Input& in) {
    // The toolbar above the keys.
    const auto& t = in.touch;
    if (t.began) {
        if (done_box.contains(t.start_x, t.start_y)) {
            press_[0] = 1;
        } else if (check_box.contains(t.start_x, t.start_y)) {
            press_[1] = 1;
        } else if (tick_box.contains(t.start_x, t.start_y) && caret_check() >= 0) {
            press_[4] = 1;
        }
        for (int i = 0; i < 2; i++) {
            if (arrow_box(i).contains(t.start_x, t.start_y)) {
                press_[2 + i] = 1;
            }
        }
    }
    if (t.tap()) {
        if (done_box.contains(t.x, t.y)) {
            return close_writer();
        }
        if (check_box.contains(t.x, t.y)) {
            return toggle_checklist();
        }
        if (tick_box.contains(t.x, t.y) && caret_check() >= 0) {
            return tick_caret();
        }
        for (int i = 0; i < 2; i++) {
            if (arrow_box(i).contains(t.x, t.y)) {
                return caret_vertical(i ? 1 : -1);
            }
        }
    }
    if (in.pressed(Button::Select)) {
        return toggle_checklist();
    }
    if (in.pad_pressed(kit::PadButton::L3) || in.pad_pressed(kit::PadButton::R3)) {
        return tick_caret();
    }
    if (in.pad_pressed(kit::PadButton::L2) || in.pad_pressed(kit::PadButton::R2)) {
        return caret_vertical(in.pad_pressed(kit::PadButton::R2) ? 1 : -1);
    }

    const std::string before = kb_.text;
    const int before_cursor = kb_.cursor;
    switch (kb_.update(in)) {
    case kit::Keyboard::Done:
    case kit::Keyboard::Cancelled:
        return close_writer(); // saved as you go: leaving keeps everything
    case kit::Keyboard::Typed:
        haptic(Haptic::Key);
        if (kb_.text != before) {
            typed(before, before_cursor);
        }
        redraw();
        break;
    case kit::Keyboard::Moved:
        if (kb_.cursor != before_cursor) {
            tidy_caret(kb_.cursor < before_cursor ? -1 : 1);
            follow_caret();
            redraw(Screen::Top);
        }
        redraw(Screen::Bottom);
        break;
    default:
        break;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Drawing.

void NotesApp::draw_top(Canvas& c) {
    font().set_scale(c.scale());
    c.fill(look().background);
    draw_page(c);
}

void NotesApp::draw_page(Canvas& c) {
    const kit::Look& L = look();
    const Note* n = current();
    if (!n) {
        kit::text(c, font(), 320, 230, tr("No notes yet"), 24, L.ink, 0);
        kit::text(c, font(), 320, 262, tr("Tap + or press Y to write one"), 16, L.muted, 0);
        return;
    }
    const bool writing = mode_ == Mode::Write;
    const int bottom = writing ? page_bottom_edit : page_bottom_list;
    const auto& l = layout();
    const std::string& s = n->text;
    const int caret = writing ? notes::caret_row(l, size_t(kb_.cursor)) : -1;
    for (size_t i = 0; i < l.rows.size(); i++) {
        const auto& r = l.rows[i];
        const int top = page_top + r.y - int(std::lround(scroll_));
        if (top + r.h < page_top - 40 || top > bottom) {
            continue;
        }
        const int base = top + (r.h - font().ascent(r.size)) / 2 + font().ascent(r.size) - 2;
        const bool ticked = r.check == 1;
        if (r.check >= 0 && r.first) {
            const int cx = r.x - notes::check_indent / 2 - 2, cy = top + r.h / 2;
            if (ticked) {
                play::disc(c, cx, cy, 10, L.accent);
                kit::line(c, cx - 5, cy, cx - 1.5, cy + 4, 2.2, L.on_accent);
                kit::line(c, cx - 1.5, cy + 4, cx + 5, cy - 4, 2.2, L.on_accent);
            } else {
                play::ring(c, cx, cy, 10, 2, 1, L.muted);
            }
        }
        const std::string part = s.substr(r.begin, r.end - r.begin);
        const int w = kit::text(c, font(), r.x, base, part, r.size, ticked ? L.muted : L.ink);
        if (ticked && w > 0) {
            c.fill_rect(r.x, base - font().ascent(r.size) / 3 - 1, w, 2, L.muted);
        }
        if (int(i) == caret) {
            const size_t at = std::max(size_t(kb_.cursor), r.begin);
            const int x = r.x + measure(s.substr(r.begin, at - r.begin), r.size);
            c.fill_rect(x, top + 5, 2, r.h - 10, L.accent);
        }
    }
    if (s.empty()) {
        kit::text(c, font(), notes::page_x + (writing ? 6 : 0), page_top + 30, tr("Title"), notes::title_size, L.muted,
                  -1, 140);
    }

    // The date over the page, on a band the text slides under.
    c.fill_rect(0, 0, 640, page_top - 8, L.background);
    for (int k = 0; k < 8; k++) {
        c.fill_rect(0, page_top - 8 + k, 640, 1, L.background, 255 - k * 30);
    }
    kit::text(c, font(), 320, 30, long_date(n->modified), 16, L.muted, 0);

    // How far down the page is.
    const double total = l.height + 24, visible = bottom - page_top;
    if (total > visible) {
        const double h = std::max(32.0, visible * visible / total);
        const double y = page_top + (visible - h) * std::clamp(scroll_ / std::max(1.0, total - visible), 0.0, 1.0);
        c.rounded_rect(630, int(y), 4, int(h), 2, L.muted, 110);
    }

    if (!writing) {
        c.fill_rect(0, page_bottom_list, 640, 480 - page_bottom_list, L.background);
        std::vector<kit::Hint> hints = {{"A", tr("Edit")}};
        if (total > visible) {
            hints.push_back({"L R", tr("Scroll")});
        }
        kit::key_hints(c, L, font(), 320, 460, hints);
    }
}

void NotesApp::draw_bottom(Canvas& c) {
    font().set_scale(c.scale());
    play::backdrop(c, look());
    if (mode_ == Mode::Write) {
        draw_writer(c);
        return;
    }
    draw_list(c);
    if (mode_ == Mode::Sheet) {
        draw_sheet(c);
    }
}

void NotesApp::draw_list(Canvas& c) {
    const kit::Look& L = look();
    const double off = list_.offset();
    const auto all = entries();
    for (const auto& e : all) {
        const Box b = row_box(e, off);
        if (b.y + b.h < list_top - 4 || b.y > list_bottom + 4) {
            continue;
        }
        if (e.note < 0) {
            kit::text(c, font(), 28, b.y + 25, tr(e.heading), 16, L.muted);
            continue;
        }
        const Note& n = notes_[size_t(e.note)];
        const bool chosen = e.note == sel_;
        if (chosen) {
            c.rounded_rect(b.x, b.y + 2, b.w, b.h - 4, 12, show_focus_ ? L.accent : L.focus);
        } else {
            const auto next = std::find_if(all.begin(), all.end(), [&](const Entry& o) { return o.y == e.y + e.h; });
            if (next != all.end() && next->note >= 0 && next->note != sel_) {
                c.fill_rect(b.x + 16, b.y + b.h - 1, b.w - 32, 1, L.line);
            }
        }
        const Rgb ink = chosen && show_focus_ ? L.on_accent : L.ink;
        const Rgb muted = chosen && show_focus_ ? L.on_accent : L.muted;
        std::string title = notes::title_of(n);
        if (title.empty()) {
            title = tr("New note");
        }
        kit::text(c, font(), b.x + 16, b.y + 28, font().fit(title, 20, b.w - 32), 20, ink);
        const std::string date = short_date(n.modified);
        const int dw = kit::text(c, font(), b.x + 16, b.y + 51, date, 16, ink, -1, 200);
        const std::string preview = notes::preview_of(n);
        if (!preview.empty()) {
            kit::text(c, font(), b.x + 16 + dw + 12, b.y + 51, font().fit(preview, 16, b.w - 44 - dw), 16, muted);
        }
    }
    if (notes_.empty()) {
        kit::text(c, font(), 320, 240, tr("No notes yet"), 24, L.ink, 0);
        kit::text(c, font(), 320, 272, tr("Tap + or press Y to write one"), 16, L.muted, 0);
    }

    // The bar over the list and the hints under it, solid so rows slide beneath.
    c.fill_rect(0, 0, 640, list_top, L.background);
    c.fill_rect(0, list_top - 1, 640, 1, L.line);
    kit::text(c, font(), 24, 48, tr("Notes"), 28, L.ink);
    play::raised(c, L, new_box.x, new_box.y, new_box.w, new_box.h, 14, L.accent, new_press_);
    const int cx = new_box.x + new_box.w / 2, cy = new_box.y + new_box.h / 2 + int(new_press_ * 2);
    kit::line(c, cx - 10, cy, cx + 10, cy, 3, L.on_accent);
    kit::line(c, cx, cy - 10, cx, cy + 10, 3, L.on_accent);
    c.fill_rect(0, list_bottom, 640, 480 - list_bottom, L.background);
    c.fill_rect(0, list_bottom, 640, 1, L.line);
    if (notes_.empty()) {
        kit::key_hints(c, L, font(), 320, 460, {{"Y", tr("New note")}});
    } else {
        const Note& n = notes_[size_t(sel_)];
        kit::key_hints(c, L, font(), 320, 460,
                       {{"A", tr("Open")},
                        {"Y", tr("New note")},
                        {"X", tr("Options")},
                        {"SELECT", tr(n.pinned ? "Unpin" : "Pin")}});
    }
    if (list_.max > 0) {
        const double visible = list_bottom - list_top, total = visible + list_.max;
        const double h = std::max(28.0, visible * visible / total);
        const double y = list_top + (visible - h) * std::clamp(off / list_.max, 0.0, 1.0);
        c.rounded_rect(632, int(y), 4, int(h), 2, L.muted, 110);
    }
    if (deleted_.there) {
        const Box& b = undo_box;
        const int mid = b.y + b.h / 2;
        play::raised(c, L, b.x, b.y, b.w, b.h, 16, L.panel, 0);
        const std::string undo = tr("Undo");
        const int w = font().measure(undo, 20), x = b.x + b.w - 20 - w;
        kit::text(c, font(), x, font().centred(20, mid), undo, 20, play::mix(L.accent, L.ink, 60));
        kit::key_badge(c, L, font(), x - 34, mid, "B");
        kit::text(c, font(), b.x + 20, font().centred(20, mid),
                  font().fit(tr("Note deleted"), 20, x - 34 - 12 - b.x - 20), 20, L.ink);
    }
}

void NotesApp::draw_sheet(Canvas& c) {
    const kit::Look& L = look();
    c.fill_rect(0, 0, 640, 480, L.shadow(), 120);
    play::card(c, L, sheet_box);
    const Note& n = notes_[size_t(sel_)];
    std::string title = notes::title_of(n);
    if (title.empty()) {
        title = tr("New note");
    }
    kit::text(c, font(), 320, sheet_box.y + 46, font().fit(title, 24, sheet_box.w - 48), 24, L.ink, 0);
    const std::string labels[3] = {tr(n.pinned ? "Unpin" : "Pin"), tr("Delete"), tr("Cancel")};
    for (int i = 0; i < 3; i++) {
        const Box b = sheet_button(i);
        const bool focus = i == sheet_focus_ && show_focus_;
        play::raised(c, L, b.x, b.y, b.w, b.h, 14, focus ? L.accent : L.panel);
        const Rgb ink = focus ? L.on_accent : i == 1 ? danger : L.ink;
        kit::text(c, font(), b.x + b.w / 2, font().centred(20, b.y + b.h / 2), labels[i], 20, ink, 0);
    }
}

// A toolbar button: glyph 0 none, 1 a ticked box, 2-5 arrows left, up, down, right.
void NotesApp::draw_tool(Canvas& c, const Box& b, double press, bool accent, int glyph, const std::string& label) {
    const kit::Look& L = look();
    play::raised(c, L, b.x, b.y, b.w, b.h, 14, accent ? L.accent : L.panel, press);
    const Rgb ink = accent ? L.on_accent : L.ink;
    const int cy = b.y + b.h / 2 + int(press * 2);
    int tx = b.x + b.w / 2;
    if (glyph == 1) {
        const int gx = b.x + 28;
        play::ring(c, gx, cy, 10, 2, 1, ink);
        kit::line(c, gx - 5, cy, gx - 1.5, cy + 4, 2.2, ink);
        kit::line(c, gx - 1.5, cy + 4, gx + 5, cy - 4, 2.2, ink);
        tx = b.x + 48 + (b.w - 56) / 2;
    } else if (glyph >= 2) {
        const int cx = b.x + b.w / 2;
        const double dx[4] = {-1, 0, 0, 1}, dy[4] = {0, -1, 1, 0};
        const double ux = dx[glyph - 2], uy = dy[glyph - 2];
        const double tipx = cx + ux * 6, tipy = cy + uy * 6;
        kit::line(c, tipx, tipy, tipx - ux * 9 - uy * 9, tipy - uy * 9 + ux * 9, 3, ink);
        kit::line(c, tipx, tipy, tipx - ux * 9 + uy * 9, tipy - uy * 9 - ux * 9, 3, ink);
        return;
    }
    const int room = glyph == 1 ? b.w - 58 : b.w - 16, size = font().measure(label, 20) <= room ? 20 : 16;
    kit::text(c, font(), tx, font().centred(size, cy), font().fit(label, size, room), size, ink, 0);
}

void NotesApp::draw_writer(Canvas& c) {
    const kit::Look& L = look();
    const Note* n = current();
    if (!n) {
        return;
    }
    std::string title = notes::title_of(*n);
    if (title.empty()) {
        title = tr("New note");
    }
    kit::text(c, font(), 24, 40, font().fit(title, 24, 592), 24, L.ink);
    kit::text(c, font(), 24, 70, tr_("Edited {0}", short_date(n->modified)), 16, L.muted);
    draw_tool(c, done_box, press_[0], true, 0, tr("Done"));
    draw_tool(c, check_box, press_[1], false, 1, tr("Checklist"));
    const int check = caret_check();
    if (check >= 0) {
        draw_tool(c, tick_box, press_[4], check == 1, 1, tr("Tick"));
    }
    for (int i = 0; i < 2; i++) {
        draw_tool(c, arrow_box(i), press_[2 + i], false, 3 + i, "");
    }
    kb_.draw(c, L, font());
    // The pad's keys, in the room under the keyboard.
    kit::key_hints(c, L, font(), 320, 436,
                   {{"START", tr("Done")}, {"X", tr("Delete")}, {"Y", tr("Shift")}, {"L R L2 R2", tr("Move")}});
    std::vector<kit::Hint> lists = {{"SELECT", tr("Checklist")}};
    if (check >= 0) {
        lists.push_back({"L3", tr("Tick")});
    }
    kit::key_hints(c, L, font(), 320, 464, lists);
}

// ---------------------------------------------------------------------------------------------------------------

// The parts with no window: what a text file becomes, and how each language writes a day.
int self_test() {
    int failed = 0;
    auto same = [&](const std::string& got, const std::string& want) {
        if (got != want) {
            failed++;
            std::printf("FAIL: \"%s\", not \"%s\"\n", got.c_str(), want.c_str());
        }
    };
    same(notes::day_text("en-GB", 1, 0, "January", 2026), "1 January 2026");
    same(notes::day_text("de-DE", 1, 0, "Januar", 2026), "1. Januar 2026");
    same(notes::day_text("fi-FI", 6, 11, "joulukuu", 0), "6. joulukuuta");
    same(notes::day_text("ru-RU", 1, 0, "январь", 2026), "1 января 2026");
    same(notes::day_text("uk-UA", 24, 7, "серпень", 0), "24 серпня");
    same(notes::day_text("pl-PL", 3, 4, "maj", 2026), "3 maja 2026");
    same(notes::day_text("es-ES", 1, 0, "enero", 2026), "1 de enero de 2026");
    same(notes::day_text("pt-BR", 7, 8, "setembro", 0), "7 de setembro");
    same(notes::day_text("fr-FR", 1, 0, "janvier", 2026), "1er janvier 2026");
    same(notes::day_text("ja-JP", 2, 0, "1月", 2026), "2026年1月2日");
    same(notes::day_text("zh-CN", 2, 0, "一月", 0), "1月2日");
    same(notes::day_text("ko-KR", 2, 0, "1월", 2026), "2026년 1월 2일");
    same(notes::day_text("vi-VN", 2, 0, "Tháng 1", 2026), "2 tháng 1, 2026");
    same(notes::plain_newlines("a\r\nb\rc\n"), "a\nb\nc\n");
    same(notes::is_text("caf\xc3\xa9\t\r\n") ? "text" : "no", "text");
    same(notes::is_text("caf\xe9") || notes::is_text(std::string("a\0b", 3)) ? "text" : "no", "no");
    std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}

int dump() {
    const auto all = read_notes(env_data_folder(), nullptr, false);
    std::vector<Note> v = all;
    sort_notes(v);
    std::printf("notes: %zu\n", v.size());
    for (const auto& n : v) {
        std::printf("note %s pinned=%d modified=%lld title=%s\n", n.id.c_str(), n.pinned ? 1 : 0, n.modified,
                    notes::title_of(n).c_str());
        std::string body = n.text;
        for (size_t at = 0; (at = body.find('\n', at)) != std::string::npos; at += 2) {
            body.replace(at, 1, "\\n");
        }
        std::printf("  text: %s\n", body.c_str());
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; i++) {
        if (std::string(argv[i]) == "--dump") {
            return dump();
        }
        if (std::string(argv[i]) == "--self-test") {
            return self_test();
        }
    }
    NotesApp app;
    kit::Options options;
    options.title = "Notes";
    options.id = "notes";
    return kit::run(app, options, argc, argv);
}
