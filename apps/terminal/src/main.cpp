// SPDX-License-Identifier: GPL-3.0-or-later
// Terminal: SSH to your computers, or a shell on the handheld. The terminal fills the top screen; the touch screen
// below holds your hosts, then a keyboard made for a shell (Esc, Tab, Ctrl, Alt, arrows, a symbols layer).
//
// The program runs on a pseudo-terminal (pty.hpp): OpenSSH's ssh from the system for hosts, bash (or sh) for the
// handheld. vt.hpp is the xterm-compatible screen, glyphs.hpp draws it in JetBrains Mono (assets/, SIL OFL 1.1).
// The handheld's own key lives in $RGDS_APP_DATA/ssh (made with ssh-keygen); /data is exFAT, which keeps no file
// modes, so each session hands ssh a 0600 copy in a private folder under /tmp.
#include "rgds/appkit.hpp"

#include "glyphs.hpp"
#include "pty.hpp"
#include "vt.hpp"

#include <SDL.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

extern char** environ;

namespace kit = rgds::appkit;
namespace fs = std::filesystem;
using kit::Box;
using kit::Rgb;

namespace {

// ---- hosts ---------------------------------------------------------------------------------------------------------

struct Host {
    std::string name, address, user, port = "22";

    std::string target() const { return user.empty() ? address : user + "@" + address; }

    std::string title() const { return name.empty() ? address : name; }

    std::string line() const {
        std::string s = target();
        if (!port.empty() && port != "22") {
            s += ":" + port;
        }
        return s;
    }

    std::string encode() const { return name + "\t" + address + "\t" + user + "\t" + port; }

    static Host decode(const std::string& s) {
        Host h;
        std::vector<std::string> parts;
        std::string part;
        std::istringstream in(s);
        while (std::getline(in, part, '\t')) {
            parts.push_back(part);
        }
        parts.resize(4);
        h.name = parts[0];
        h.address = parts[1];
        h.user = parts[2];
        h.port = parts[3].empty() ? "22" : parts[3];
        return h;
    }
};

std::string clean_field(const std::string& s, size_t max = 120) {
    std::string out;
    for (char c : s) {
        if (c != '\t' && c != '\n' && c != '\r') {
            out += c;
        }
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    size_t start = out.find_first_not_of(' ');
    out = start == std::string::npos ? "" : out.substr(start);
    return out.substr(0, max);
}

// Keeps characters ssh's command line would otherwise read as options or shell syntax out of addresses and names.
bool safe_word(const std::string& s) {
    if (s.empty() || s[0] == '-') {
        return false;
    }
    for (char c : s) {
        if (!(std::isalnum(static_cast<unsigned char>(c)) || std::string("._-:[]%@").find(c) != std::string::npos)) {
            return false;
        }
    }
    return true;
}

bool valid_port(const std::string& s) {
    if (s.empty() || s.size() > 5) {
        return false;
    }
    for (char c : s) {
        if (!std::isdigit(static_cast<unsigned char>(c))) {
            return false;
        }
    }
    int v = std::atoi(s.c_str());
    return v > 0 && v < 65536;
}

std::string read_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// Both key operations have fixed arguments. Keep file names and the host comment as individual arguments.
bool keygen(std::vector<std::string> args, std::string* output = nullptr) {
    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (auto& arg : args) {
        argv.push_back(arg.data());
    }
    argv.push_back(nullptr);
    int fds[2];
    if (pipe(fds) < 0) {
        return false;
    }
    const pid_t pid = fork();
    if (pid == 0) {
        close(fds[0]);
        const int null = open("/dev/null", O_RDWR);
        if (null < 0 || dup2(null, STDIN_FILENO) < 0 || dup2(null, STDERR_FILENO) < 0 ||
            dup2(fds[1], STDOUT_FILENO) < 0) {
            _exit(127);
        }
        if (null > STDERR_FILENO) {
            close(null);
        }
        if (fds[1] > STDERR_FILENO) {
            close(fds[1]);
        }
        execvp(argv[0], argv.data());
        _exit(127);
    }
    close(fds[1]);
    if (pid < 0) {
        close(fds[0]);
        return false;
    }
    char buf[512];
    ssize_t n;
    while ((n = read(fds[0], buf, sizeof(buf))) != 0) {
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (output) {
            output->append(buf, size_t(n));
        }
    }
    close(fds[0]);
    int status = 0;
    pid_t done;
    do {
        done = waitpid(pid, &status, 0);
    } while (done < 0 && errno == EINTR);
    return done == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

std::string program_dir(const char* argv0) {
    if (const char* d = std::getenv("RGDS_APP_DIR"); d && *d) {
        return d;
    }
    std::error_code ec;
    fs::path p = fs::canonical(fs::path(argv0), ec);
    if (ec) {
        p = fs::absolute(fs::path(argv0), ec);
    }
    return p.parent_path().string();
}

std::string g_app_dir;

// ---- colours -------------------------------------------------------------------------------------------------------

struct Palette {
    Rgb fg, bg;
    Rgb ansi[16];
};

Palette dark_palette() {
    Palette p;
    p.bg = Rgb::hex(0x14171d);
    p.fg = Rgb::hex(0xd7dde8);
    const uint32_t c[16] = {0x454c59, 0xe06c75, 0x98c379, 0xe5c07b, 0x61afef, 0xc678dd, 0x56b6c2, 0xc8ccd4,
                            0x6b7384, 0xff7b86, 0xb5e48c, 0xffd68a, 0x86c5ff, 0xde9cf2, 0x7fd8e2, 0xffffff};
    for (int i = 0; i < 16; i++) {
        p.ansi[i] = Rgb::hex(c[i]);
    }
    return p;
}

Palette light_palette() {
    Palette p;
    p.bg = Rgb::hex(0xfbfbfa);
    p.fg = Rgb::hex(0x2f333b);
    const uint32_t c[16] = {0x2f333b, 0xd1383d, 0x3f8f3a, 0xa86d00, 0x2f6fdb, 0xa33ea8, 0x0a7f96, 0x8c9099,
                            0x5f6470, 0xe5484d, 0x4fa64a, 0xc28400, 0x4a84ec, 0xbb52c0, 0x1696ae, 0xc4c7cd};
    for (int i = 0; i < 16; i++) {
        p.ansi[i] = Rgb::hex(c[i]);
    }
    return p;
}

Rgb palette_colour(const Palette& p, int i) {
    if (i < 16) {
        return p.ansi[i];
    }
    if (i < 232) {
        static const int level[6] = {0, 95, 135, 175, 215, 255};
        i -= 16;
        return Rgb{uint8_t(level[i / 36]), uint8_t(level[(i / 6) % 6]), uint8_t(level[i % 6])};
    }
    uint8_t v = uint8_t(8 + 10 * (i - 232));
    return Rgb{v, v, v};
}

// ---- the keyboard below a session ----------------------------------------------------------------------------------

enum class KeyKind {
    Char,
    Special,
    Shift,
    Ctrl,
    Alt,
    Symbols,
    Interrupt
};

struct TermKey {
    KeyKind kind = KeyKind::Char;
    std::string label, out, shifted; // Char: what it types, and with Shift
    term::Key key = term::Key::Enter;
    double units = 1;
    bool repeat = false;
    Box box;
};

struct Layer {
    std::vector<std::vector<TermKey>> rows;
};

TermKey ch(const std::string& out, const std::string& shifted = "") {
    TermKey k;
    k.out = out;
    k.shifted = shifted.empty() ? out : shifted;
    k.label = out;
    k.repeat = true;
    return k;
}

TermKey special(const std::string& label, term::Key key, double units = 1, bool repeat = false) {
    TermKey k;
    k.kind = KeyKind::Special;
    k.label = label;
    k.key = key;
    k.units = units;
    k.repeat = repeat;
    return k;
}

TermKey modifier(KeyKind kind, const std::string& label, double units = 1) {
    TermKey k;
    k.kind = kind;
    k.label = label;
    k.units = units;
    return k;
}

constexpr int kb_top = 62, kb_rows = 6;

std::vector<TermKey> letters(const std::string& lower, const std::string& upper) {
    std::vector<TermKey> row;
    row.reserve(lower.size());
    for (size_t i = 0; i < lower.size(); i++) {
        row.push_back(ch(std::string(1, lower[i]), std::string(1, upper[i])));
    }
    return row;
}

std::vector<TermKey> symbols(const std::string& s) {
    std::vector<TermKey> row;
    for (char c : s) {
        row.push_back(ch(std::string(1, c)));
    }
    return row;
}

void place(Layer& layer) {
    const double left = 6, width = 628, pitch_y = (480.0 - kb_top - 4) / kb_rows, key_h = pitch_y - 6;
    for (size_t r = 0; r < layer.rows.size(); r++) {
        auto& row = layer.rows[r];
        double total = 0;
        for (auto& k : row) {
            total += k.units;
        }
        const double unit = width / std::max(10.0, total);
        double x = left + (width - unit * total) / 2;
        for (auto& k : row) {
            const double w = unit * k.units;
            k.box = Box{int(std::lround(x + 2.5)), int(std::lround(kb_top + r * pitch_y)), int(std::lround(w - 5)),
                        int(std::lround(key_h))};
            x += w;
        }
    }
}

Layer letters_layer() {
    Layer l;
    l.rows.push_back({special("Esc", term::Key::Escape), special("Tab", term::Key::Tab),
                      modifier(KeyKind::Ctrl, "Ctrl"), modifier(KeyKind::Alt, "Alt"), ch("-", "_"), ch("/", "?"),
                      special("", term::Key::Left, 1, true), special("", term::Key::Up, 1, true),
                      special("", term::Key::Down, 1, true), special("", term::Key::Right, 1, true)});
    l.rows.push_back(letters("1234567890", "!@#$%^&*()"));
    l.rows.push_back(letters("qwertyuiop", "QWERTYUIOP"));
    l.rows.push_back(letters("asdfghjkl.", "ASDFGHJKL:"));
    auto row4 = letters("zxcvbnm", "ZXCVBNM");
    row4.insert(row4.begin(), modifier(KeyKind::Shift, "Shift", 1.5));
    row4.push_back(special("", term::Key::Backspace, 1.5, true));
    l.rows.push_back(row4);
    TermKey space = ch(" ");
    space.units = 4;
    space.label = "";
    l.rows.push_back({modifier(KeyKind::Symbols, "#+=", 1.5), ch("~", "`"), space, ch("|", "\\"),
                      special("Enter", term::Key::Enter, 2.5)});
    place(l);
    return l;
}

Layer symbols_layer() {
    Layer l = letters_layer();
    l.rows[1] = symbols("!@#$%^&*()");
    l.rows[2] = symbols("`\"'=+_[]{}");
    l.rows[3] = symbols("\\|;:<>,?.~");
    std::vector<TermKey> row4 = {modifier(KeyKind::Shift, "Shift", 1.5),
                                 special("Home", term::Key::Home),
                                 special("End", term::Key::End),
                                 special("PgUp", term::Key::PageUp, 1, true),
                                 special("PgDn", term::Key::PageDown, 1, true),
                                 special("Del", term::Key::Delete, 1, true)};
    TermKey interrupt = modifier(KeyKind::Interrupt, "^C");
    row4.push_back(interrupt);
    row4.push_back(special("", term::Key::Backspace, 1.5, true));
    l.rows[4] = row4;
    l.rows[5][0].label = "abc";
    place(l);
    return l;
}

// ---- the app -------------------------------------------------------------------------------------------------------

enum class Page {
    Hosts,
    Edit,
    Key,
    Session
};

enum class Kind {
    Local,
    Ssh,
    AddKey
};

constexpr int text_sizes[3] = {13, 16, 20};        // the terminal's three text sizes, in layout pixels
constexpr int baked[6] = {13, 16, 20, 21, 26, 32}; // assets/mono-<px>.rgmf
constexpr int row_h = 72, list_top = 64, list_bottom = 432;

class TerminalApp : public kit::App {
public:
    ~TerminalApp() override {
        if (pty_.fd() >= 0) {
            unwatch_fd(pty_.fd());
        }
        pty_.hang_up();
        drop_key_copy();
    }

    void load(const kit::Store& s) override {
        hosts_.clear();
        for (const auto& line : s.list("hosts")) {
            Host h = Host::decode(line);
            if (!h.address.empty()) {
                hosts_.push_back(h);
            }
        }
        selected_ = int(std::clamp<long>(s.integer("selected", 0), 0, long(hosts_.size()) + 1));
        text_size_ = int(std::clamp<long>(s.integer("text_size", 0), 0, 2));
        letters_ = letters_layer();
        symbols_ = symbols_layer();
        scale_ = panel_scale();
        relayout();
    }

    void save(kit::Store& s) const override {
        std::vector<std::string> lines;
        lines.reserve(hosts_.size());
        for (const auto& h : hosts_) {
            lines.push_back(h.encode());
        }
        s.set_list("hosts", lines);
        s.set("selected", selected_);
        s.set("text_size", text_size_);
    }

    void update(const kit::Input& in, double) override {
        if (!feed_text.empty()) {
            show_fed(feed_text);
            feed_text.clear();
        }
        pump();
        switch (page_) {
        case Page::Hosts:
            update_hosts(in);
            break;
        case Page::Edit:
            update_edit(in);
            break;
        case Page::Key:
            update_key(in);
            break;
        case Page::Session:
            update_session(in);
            break;
        }
        if (confirm_ && int32_t(now() - confirm_until_) >= 0) {
            confirm_ = 0;
            redraw(kit::Screen::Bottom);
        }
        if (confirm_) {
            wake_in(int(confirm_until_ - now()) + 5);
        }
    }

    void raw_event(const kit::RawEvent& r) override {
        if (page_ != Page::Session || ended_ || !r.sdl) {
            return;
        }
        const SDL_Event& e = *static_cast<const SDL_Event*>(r.sdl);
        if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) {
            ctrl_down_ = (e.key.keysym.mod & KMOD_CTRL) != 0;
            alt_down_ = (e.key.keysym.mod & KMOD_ALT) != 0;
        }
        if (e.type == SDL_TEXTINPUT && !r.injected) {
            if (ctrl_down_) {
                return; // the key event sent it
            }
            std::string t = e.text.text;
            send(alt_down_ ? "\x1b" + t : t);
            return;
        }
        if (e.type != SDL_KEYDOWN || r.injected || on_device()) {
            return; // on the handheld the pad's buttons come as keys too; the pad path has them
        }
        const SDL_Keycode k = e.key.keysym.sym;
        int mods = (e.key.keysym.mod & KMOD_SHIFT ? term::ModShift : 0) | (alt_down_ ? term::ModAlt : 0) |
                   (ctrl_down_ ? term::ModCtrl : 0);
        if (ctrl_down_ && k >= 0x20 && k < 0x7f) {
            send(term::Screen::text(uint32_t(k), mods));
            return;
        }
        switch (k) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            send(screen_.key(term::Key::Enter, mods));
            break;
        case SDLK_BACKSPACE:
            send(screen_.key(term::Key::Backspace, mods));
            break;
        case SDLK_DELETE:
            send(screen_.key(term::Key::Delete, mods));
            break;
        case SDLK_HOME:
            send(screen_.key(term::Key::Home, mods));
            break;
        case SDLK_END:
            send(screen_.key(term::Key::End, mods));
            break;
        case SDLK_PAGEUP:
            send(screen_.key(term::Key::PageUp, mods));
            break;
        case SDLK_PAGEDOWN:
            send(screen_.key(term::Key::PageDown, mods));
            break;
        default:
            break;
        }
    }

    void draw_top(kit::Canvas& c) override {
        const float s = c.scale();
        if (std::fabs(s - scale_) > .001f) {
            scale_ = s;
            relayout();
        }
        if (page_ == Page::Session) {
            draw_terminal(c);
            return;
        }
        draw_top_page(c);
    }

    void draw_bottom(kit::Canvas& c) override {
        switch (page_) {
        case Page::Hosts:
            draw_hosts(c);
            break;
        case Page::Edit:
            draw_edit(c);
            break;
        case Page::Key:
            draw_key_page(c);
            break;
        case Page::Session:
            draw_session(c);
            break;
        }
    }

    std::string feed_text; // --feed

    // ---- tests -------------------------------------------------------------------------------------------------
    // --feed PATH: a session page showing what the file holds, as a program had written it (no program runs). For
    // screenshots of the drawing.
    void show_fed(const std::string& text) {
        relayout();
        screen_.reset(screen_.cols(), screen_.rows());
        screen_.feed(text);
        session_title_ = "demo";
        page_ = Page::Session;
        ended_ = false;
        redraw();
    }

    // Runs `command` through /bin/sh on a pseudo-terminal of 40x10 and prints the screen once it ends.
    static int pty_test(const std::string& command) {
        term::Screen screen(40, 10);
        term::Pty pty;
        std::string error;
        std::vector<std::string> env = {"TERM=xterm-256color", "PATH=/usr/bin:/bin"};
        if (!pty.start({"/bin/sh", "-c", command}, env, "/", 40, 10, error)) {
            std::cerr << error << "\n";
            return 1;
        }
        std::string buf;
        for (int i = 0; i < 500; i++) {
            buf.clear();
            bool open = pty.read(buf);
            screen.feed(buf);
            pty.write(screen.take_reply());
            pty.flush();
            if (!open) {
                break;
            }
            usleep(10000);
        }
        for (int i = 0; i < 100 && !pty.reap(); i++) {
            usleep(10000);
        }
        for (int y = 0; y < screen.rows(); y++) {
            std::string line;
            for (const auto& cell : screen.line(y)) {
                if (cell.width) {
                    term::append_utf8(line, cell.cp);
                }
            }
            while (!line.empty() && line.back() == ' ') {
                line.pop_back();
            }
            std::cout << line << "\n";
        }
        std::cout << "exit: " << pty.exit_status() << "\n";
        return 0;
    }

private:
    // ---- environment -------------------------------------------------------------------------------------------
    static bool on_device() {
        const char* v = std::getenv("SDL_VIDEODRIVER");
        return v && std::string(v) == "kmsdrm";
    }

    static float panel_scale() {
        const char* w = std::getenv("RGDS_PANEL_WIDTH");
        int width = w ? std::atoi(w) : 640;
        return width > 0 ? float(width) / 640.0f : 1.0f;
    }

    std::string ssh_dir() const { return (fs::path(data_dir()) / "ssh").string(); }

    std::string key_path() const { return ssh_dir() + "/id_ed25519"; }

    bool have_key() const {
        std::error_code ec;
        return fs::exists(key_path(), ec) && fs::exists(key_path() + ".pub", ec);
    }

    std::string private_dir() const {
        const char* t = std::getenv("TMPDIR");
        std::string base = t && *t ? t : "/tmp";
        while (base.size() > 1 && base.back() == '/') {
            base.pop_back();
        }
        return base + "/rgds-terminal-" + std::to_string(getuid());
    }

    // The key, readable by us alone, where ssh accepts it (exFAT keeps no modes).
    std::string key_copy() {
        if (!have_key()) {
            return "";
        }
        const std::string dir = private_dir();
        mkdir(dir.c_str(), 0700);
        chmod(dir.c_str(), 0700);
        const std::string path = dir + "/id_ed25519";
        std::string text = read_file(key_path());
        unlink(path.c_str());
        int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (fd < 0) {
            return "";
        }
        bool ok = ::write(fd, text.data(), text.size()) == ssize_t(text.size());
        ::close(fd);
        return ok ? path : "";
    }

    void drop_key_copy() {
        const std::string path = private_dir() + "/id_ed25519";
        unlink(path.c_str());
    }

    std::vector<std::string> child_env() const {
        std::vector<std::string> env;
        for (char** e = environ; e && *e; e++) {
            std::string v = *e;
            if (v.rfind("TERM=", 0) == 0 || v.rfind("COLORTERM=", 0) == 0 || v.rfind("LINES=", 0) == 0 ||
                v.rfind("COLUMNS=", 0) == 0 || v.rfind("SDL_", 0) == 0) {
                continue;
            }
            env.push_back(v);
        }
        env.push_back("TERM=xterm-256color");
        env.push_back("COLORTERM=truecolor");
        if (!std::getenv("LANG") && !std::getenv("LC_ALL")) {
            env.push_back("LANG=C.UTF-8");
        }
        if (!std::getenv("PATH")) {
            env.push_back("PATH=/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin");
        }
        return env;
    }

    std::vector<std::string> ssh_args(const Host& h) {
        std::error_code ec;
        fs::create_directories(ssh_dir(), ec);
        std::vector<std::string> a = {"ssh",
                                      "-F",
                                      "/dev/null",
                                      "-o",
                                      "UserKnownHostsFile=" + ssh_dir() + "/known_hosts",
                                      "-o",
                                      "StrictHostKeyChecking=ask",
                                      "-o",
                                      "ServerAliveInterval=30",
                                      "-o",
                                      "UpdateHostKeys=no"};
        const std::string key = key_copy();
        if (!key.empty()) {
            a.push_back("-i");
            a.push_back(key);
        }
        a.push_back("-p");
        a.push_back(valid_port(h.port) ? h.port : "22");
        a.push_back("--");
        a.push_back(h.target());
        return a;
    }

    // ---- sessions ----------------------------------------------------------------------------------------------
    const term::MonoFont* font_for(int px) {
        int best = baked[0];
        for (int b : baked) {
            if (std::abs(b - px) < std::abs(best - px)) {
                best = b;
            }
        }
        auto it = fonts_.find(best);
        if (it == fonts_.end()) {
            term::MonoFont f;
            if (!f.load(g_app_dir + "/assets/mono-" + std::to_string(best) + ".rgmf")) {
                std::cerr << "terminal: no font " << best << " in " << g_app_dir << "/assets\n";
            }
            it = fonts_.emplace(best, std::move(f)).first;
        }
        return it->second.loaded() ? &it->second : nullptr;
    }

    void relayout() {
        mono_ = font_for(int(std::lround(text_sizes[text_size_] * scale_)));
        const int pw = int(std::lround(640 * scale_)), ph = int(std::lround(480 * scale_));
        if (!mono_) {
            return;
        }
        const int cols = std::max(10, pw / mono_->cell_w), rows = std::max(4, ph / mono_->cell_h);
        origin_x_ = (pw - cols * mono_->cell_w) / 2;
        origin_y_ = (ph - rows * mono_->cell_h) / 2;
        if (cols != screen_.cols() || rows != screen_.rows()) {
            screen_.resize(cols, rows);
            pty_.resize(cols, rows);
        }
        view_scroll_ = std::min(view_scroll_, int(screen_.history().size()));
        redraw();
    }

    void start(Kind kind, int host) {
        if (pty_.fd() >= 0) {
            unwatch_fd(pty_.fd());
        }
        pty_.hang_up();
        relayout();
        std::vector<std::string> argv;
        std::string cwd = data_dir();
        if (kind == Kind::Local) {
            const char* shell = std::getenv("SHELL");
            if (!on_device() && shell && access(shell, X_OK) == 0) {
                argv = {shell, "-l"};
            } else if (access("/bin/bash", X_OK) == 0) {
                argv = {"/bin/bash", "-l"};
            } else {
                argv = {"/bin/sh", "-l"};
            }
            session_title_ = tr("This handheld");
        } else {
            const Host& h = hosts_[size_t(host)];
            if (!safe_word(h.address) || (!h.user.empty() && !safe_word(h.user))) {
                toast(tr("That address has characters ssh cannot use"), 3);
                return;
            }
            argv = ssh_args(h);
            session_title_ = h.title();
            if (kind == Kind::AddKey) {
                if (!have_key()) {
                    toast(tr("Make a key first"), 2);
                    return;
                }
                std::vector<std::string> wrapped = {
                    "/bin/sh", "-c",
                    "cat \"$0\" | exec \"$@\" 'umask 077; mkdir -p ~/.ssh && cat >> ~/.ssh/authorized_keys && echo "
                    "Key added.'",
                    key_path() + ".pub"};
                wrapped.insert(wrapped.end(), argv.begin(), argv.end());
                argv = std::move(wrapped);
                session_title_ = tr("Adding your key") + ": " + h.title();
            }
        }
        screen_.reset(screen_.cols(), screen_.rows());
        std::string error;
        if (!pty_.start(argv, child_env(), cwd, screen_.cols(), screen_.rows(), error)) {
            toast(error, 3);
            return;
        }
        watch_fd(pty_.fd());
        kind_ = kind;
        host_ = host;
        ended_ = false;
        view_scroll_ = 0;
        shift_ = ctrl_ = alt_ = 0;
        layer_symbols_ = false;
        page_ = Page::Session;
        text_input(true);
        haptic(Haptic::Launch);
        redraw();
    }

    void finish() {
        if (pty_.fd() >= 0) {
            unwatch_fd(pty_.fd());
        }
        int status = -1;
        for (int i = 0; i < 50 && !pty_.reap(); i++) {
            usleep(2000);
        }
        status = pty_.exit_status();
        pty_.hang_up();
        drop_key_copy();
        ended_ = true;
        std::string note = kind_ == Kind::Local ? tr("Shell closed") : tr("Connection closed");
        if (status > 0 && status != 255) {
            note += " (" + std::to_string(status) + ")";
        } else if (status == 255 && kind_ != Kind::Local) {
            note = tr("Could not connect");
        }
        screen_.feed("\r\n\x1b[0;2m[" + note + "]\x1b[0m\r\n");
        view_scroll_ = 0;
        haptic(Haptic::Back);
        redraw();
    }

    // Reads what the program wrote, answers it and sends what waits.
    void pump() {
        if (pty_.fd() < 0) {
            return;
        }
        std::string buf;
        bool open = pty_.read(buf);
        if (!buf.empty()) {
            screen_.feed(buf);
            if (buf.size() >= (1u << 18)) {
                animate(); // more waits: come back next frame, drawing in between
            }
        }
        pty_.write(screen_.take_reply());
        pty_.flush();
        if (pty_.pending()) {
            animate();
        }
        if (int n = screen_.take_scrolled(); n && view_scroll_ > 0) {
            view_scroll_ = std::min(int(screen_.history().size()), view_scroll_ + n);
        }
        if (screen_.take_bell()) {
            haptic(Haptic::Tick);
        }
        if (screen_.take_dirty()) {
            redraw(kit::Screen::Top);
            if (screen_.title() != shown_title_) {
                shown_title_ = screen_.title();
                redraw(kit::Screen::Bottom);
            }
        }
        if (!open) {
            finish();
        }
    }

    void send(const std::string& s) {
        if (s.empty() || ended_ || pty_.fd() < 0) {
            return;
        }
        if (view_scroll_) {
            view_scroll_ = 0;
            redraw(kit::Screen::Top);
        }
        pty_.write(s);
        pty_.flush();
        if (pty_.pending()) {
            animate();
        }
    }

    int mods() const { return (shift_ ? term::ModShift : 0) | (alt_ ? term::ModAlt : 0) | (ctrl_ ? term::ModCtrl : 0); }

    // One-shot modifiers end after one key; locked ones (tapped twice) stay.
    void used_mods() {
        bool changed = false;
        for (int* m : {&shift_, &ctrl_, &alt_}) {
            if (*m == 1) {
                *m = 0;
                changed = true;
            }
        }
        if (changed) {
            redraw(kit::Screen::Bottom);
        }
    }

    void press_key(const TermKey& k) {
        switch (k.kind) {
        case KeyKind::Char: {
            const bool shifted = shift_ != 0;
            const std::string& out = shifted ? k.shifted : k.out;
            uint32_t cp = static_cast<unsigned char>(out[0]);
            int m = (alt_ ? term::ModAlt : 0) | (ctrl_ ? term::ModCtrl : 0);
            send(m ? term::Screen::text(cp, m) : out);
            used_mods();
            break;
        }
        case KeyKind::Special:
            send(screen_.key(k.key, mods()));
            used_mods();
            break;
        case KeyKind::Interrupt:
            send("\x03");
            used_mods();
            break;
        case KeyKind::Shift:
        case KeyKind::Ctrl:
        case KeyKind::Alt: {
            int& m = k.kind == KeyKind::Shift ? shift_ : k.kind == KeyKind::Ctrl ? ctrl_ : alt_;
            uint32_t& last = k.kind == KeyKind::Shift ? shift_at_ : k.kind == KeyKind::Ctrl ? ctrl_at_ : alt_at_;
            if (m == 0) {
                m = 1;
            } else if (m == 1 && now() - last < 400) {
                m = 2; // tapped twice: locked
            } else {
                m = 0;
            }
            last = now();
            break;
        }
        case KeyKind::Symbols:
            layer_symbols_ = !layer_symbols_;
            break;
        }
        haptic(Haptic::Key);
        redraw(kit::Screen::Bottom);
    }

    const Layer& layer() const { return layer_symbols_ ? symbols_ : letters_; }

    const TermKey* key_at(int x, int y) const {
        for (const auto& row : layer().rows) {
            for (const auto& k : row) {
                if (k.box.contains(x, y)) {
                    return &k;
                }
            }
        }
        return nullptr;
    }

    Box strip_button(int i) const { // from the right: 0 close, 1 bigger text, 2 smaller text
        if (i == 0) {
            return Box{634 - 116, 6, 116, 48};
        }
        return Box{634 - 116 - i * (64 + 8), 6, 64, 48};
    }

    Box ended_button(int i) const { return Box{i == 0 ? 60 : 340, 300, 240, 72}; }

    // delta +1 bigger, -1 smaller; 0 cycles (START). At either end the button only bumps.
    void change_text_size(int delta) {
        const int next = delta == 0 ? (text_size_ + 1) % 3 : std::clamp(text_size_ + delta, 0, 2);
        if (next == text_size_) {
            haptic(Haptic::Edge);
            return;
        }
        text_size_ = next;
        relayout();
        save_soon();
        haptic(Haptic::Select);
    }

    void leave_session() {
        if (pty_.fd() >= 0) {
            unwatch_fd(pty_.fd());
        }
        pty_.hang_up();
        drop_key_copy();
        ended_ = true;
        page_ = kind_ == Kind::AddKey ? Page::Edit : Page::Hosts;
        if (page_ == Page::Edit) {
            open_editor(host_);
        }
        text_input(false);
        confirm_ = 0;
        redraw();
    }

    void update_session(const kit::Input& in) {
        // Scrolling back: L/R a page, a drag on the top panel's touchscreen.
        const int page = std::max(1, screen_.rows() - 2), most = int(screen_.history().size());
        auto scroll_to = [&](int v) {
            v = std::clamp(v, 0, most);
            if (v != view_scroll_) {
                view_scroll_ = v;
                redraw(kit::Screen::Top);
            }
        };
        if (in.pressed(kit::Button::L)) {
            scroll_to(view_scroll_ + page);
        }
        if (in.pressed(kit::Button::R)) {
            scroll_to(view_scroll_ - page);
        }
        if (in.top_touch.began) {
            drag_scroll_ = view_scroll_;
        }
        if (in.top_touch.down && in.top_touch.moved && mono_) {
            const double cell = mono_->cell_h / scale_;
            scroll_to(drag_scroll_ + int((in.top_touch.y - in.top_touch.start_y) / cell));
        }

        if (ended_) {
            if (in.pressed(kit::Button::A) || (in.touch.tap() && ended_button(0).contains(in.touch.x, in.touch.y))) {
                start(kind_, host_);
                return;
            }
            if (in.pressed(kit::Button::B) || (in.touch.tap() && ended_button(1).contains(in.touch.x, in.touch.y))) {
                leave_session();
                return;
            }
            if (in.pressed(kit::Button::Start)) {
                change_text_size(0);
            }
            return;
        }

        // The pad.
        const int m = mods();

        struct Pad {
            kit::Button b;
            term::Key k;
        };

        static const Pad pad[] = {{kit::Button::Up, term::Key::Up},     {kit::Button::Down, term::Key::Down},
                                  {kit::Button::Left, term::Key::Left}, {kit::Button::Right, term::Key::Right},
                                  {kit::Button::A, term::Key::Enter},   {kit::Button::B, term::Key::Backspace},
                                  {kit::Button::Y, term::Key::Escape},  {kit::Button::Select, term::Key::Tab}};
        for (const auto& p : pad) {
            if (in.pressed(p.b)) {
                send(screen_.key(p.k, m));
                used_mods();
            }
        }
        if (in.pressed(kit::Button::X)) {
            ctrl_ = ctrl_ ? 0 : 1;
            haptic(Haptic::Key);
            redraw(kit::Screen::Bottom);
        }
        if (in.pressed(kit::Button::Start)) {
            change_text_size(0);
        }

        // The strip's buttons and the keys: every finger that comes down presses its key (fast typing rolls over).
        for (const auto& t : in.touches) {
            if (t.screen != kit::Screen::Bottom) {
                continue;
            }
            const int x = int(t.x), y = int(t.y);
            if (t.phase == 0) {
                if (strip_button(0).contains(x, y)) {
                    if (confirm_ == 1) {
                        leave_session();
                        return;
                    }
                    confirm_ = 1;
                    confirm_until_ = now() + 2500;
                    haptic(Haptic::Hold);
                    redraw(kit::Screen::Bottom);
                    continue;
                }
                if (strip_button(1).contains(x, y)) {
                    change_text_size(1);
                    continue;
                }
                if (strip_button(2).contains(x, y)) {
                    change_text_size(-1);
                    continue;
                }
                if (const TermKey* k = key_at(x, y)) {
                    press_key(*k);
                    held_[t.finger] = Held{k->box, k->repeat, now() + 420};
                }
            } else if (t.phase == 2) {
                held_.erase(t.finger);
                redraw(kit::Screen::Bottom);
            }
        }
        // Held keys repeat.
        for (auto it = held_.begin(); it != held_.end();) {
            bool still = false;
            for (const auto& f : in.fingers) {
                if (f.finger == it->first && f.screen == kit::Screen::Bottom) {
                    still = true;
                }
            }
            if (!still) {
                it = held_.erase(it);
                redraw(kit::Screen::Bottom);
                continue;
            }
            if (it->second.repeat && int32_t(now() - it->second.next) >= 0) {
                if (const TermKey* k = key_at(it->second.box.x + 2, it->second.box.y + 2)) {
                    press_key(*k);
                }
                it->second.next = now() + 55;
            }
            if (it->second.repeat) {
                wake_in(std::max(1, int(int32_t(it->second.next - now()))));
            }
            ++it;
        }
    }

    // ---- the hosts page ----------------------------------------------------------------------------------------
    int rows_count() const { return int(hosts_.size()) + 2; } // the handheld, the hosts, "Add a host"

    Box row_box(int i) const {
        const int y = list_top + i * row_h - int(std::lround(list_.offset()));
        return world_box({24, y, 592, row_h - 10}, {i % 2 ? 40 : 24, y, 576, row_h - 10},
                         {32, y, 584, row_h - 6});
    }

    Box edit_box(int i) const {
        Box b = row_box(i);
        return Box{b.x + b.w - 96, b.y + 7, 84, b.h - 14};
    }

    Box key_button() const { return Box{448, 8, 168, 46}; }

    void keep_visible(bool glide) {
        const int y = selected_ * row_h, view = list_bottom - list_top;
        int target = list_.scroll;
        if (y < target) {
            target = y;
        } else if (y + row_h > target + view) {
            target = y + row_h - view;
        }
        if (glide) {
            list_.to(target, now(), animations());
        } else {
            list_.scroll = std::clamp(target, list_.min, list_.max);
        }
    }

    void activate(int i) {
        if (i == 0) {
            start(Kind::Local, -1);
        } else if (i <= int(hosts_.size())) {
            start(Kind::Ssh, i - 1);
        } else {
            open_editor(-1);
        }
    }

    void update_hosts(const kit::Input& in) {
        list_.max = std::max(0, rows_count() * row_h - (list_bottom - list_top));
        const int before = selected_;
        if (in.pressed(kit::Button::Up)) {
            selected_ = std::max(0, selected_ - 1);
        }
        if (in.pressed(kit::Button::Down)) {
            selected_ = std::min(rows_count() - 1, selected_ + 1);
        }
        if (selected_ != before) {
            haptic(Haptic::Tick);
            keep_visible(true);
            redraw();
        }
        if (in.pressed(kit::Button::A)) {
            activate(selected_);
            return;
        }
        if (in.pressed(kit::Button::X) && selected_ >= 1 && selected_ <= int(hosts_.size())) {
            open_editor(selected_ - 1);
            return;
        }
        if (in.pressed(kit::Button::Y)) {
            open_key_page();
            return;
        }
        if (in.pressed(kit::Button::Start)) {
            change_text_size(0);
        }
        bool dragging = false;
        if ((in.touch.down || in.touch.ended) && in.touch.start_y >= list_top && in.touch.start_y < list_bottom) {
            dragging = list_.touch(in, now());
        }
        if (in.touch.tap()) {
            const int x = in.touch.x, y = in.touch.y;
            if (key_button().contains(x, y)) {
                open_key_page();
                return;
            }
            if (y >= list_top && y < list_bottom) {
                for (int i = 0; i < rows_count(); i++) {
                    if (i >= 1 && i <= int(hosts_.size()) && edit_box(i).contains(x, y)) {
                        selected_ = i;
                        open_editor(i - 1);
                        return;
                    }
                    if (row_box(i).contains(x, y)) {
                        selected_ = i;
                        haptic(Haptic::Select);
                        activate(i);
                        return;
                    }
                }
            }
        }
        if (list_.step(now()) || dragging) {
            animate();
            redraw(kit::Screen::Bottom);
        }
    }

    // ---- the editor --------------------------------------------------------------------------------------------
    void open_editor(int host) {
        editing_ = host;
        draft_ = host >= 0 && host < int(hosts_.size()) ? hosts_[size_t(host)] : Host{};
        field_ = -1;
        focus_ = 0;
        page_ = Page::Edit;
        confirm_ = 0;
        text_input(false);
        haptic(Haptic::Open);
        redraw();
    }

    std::string field_label(int i) const {
        static const char* names[] = {"Name", "Address", "User name", "Port"};
        return tr(names[i]);
    }

    std::string& field(int i) {
        return i == 0 ? draft_.name : i == 1 ? draft_.address : i == 2 ? draft_.user : draft_.port;
    }

    Box field_box(int i) const { return Box{24, 64 + i * 68, 592, 58}; }

    // The buttons under the fields: Delete, Add my key (saved hosts only), Save.
    std::vector<int> buttons() const {
        std::vector<int> b;
        if (editing_ >= 0) {
            b.push_back(0);
            b.push_back(1);
        }
        b.push_back(2);
        return b;
    }

    Box button_box(int slot, int count) const {
        const int w = (592 - (count - 1) * 12) / count;
        return Box{24 + slot * (w + 12), 346, w, 60};
    }

    bool commit_draft() {
        draft_.name = clean_field(draft_.name, 60);
        draft_.address = clean_field(draft_.address, 255);
        draft_.user = clean_field(draft_.user, 64);
        draft_.port = clean_field(draft_.port, 5);
        if (draft_.port.empty()) {
            draft_.port = "22";
        }
        if (draft_.address.empty()) {
            toast(tr("Type the host's address"), 2);
            return false;
        }
        if (!safe_word(draft_.address) || (!draft_.user.empty() && !safe_word(draft_.user))) {
            toast(tr("That address has characters ssh cannot use"), 3);
            return false;
        }
        if (!valid_port(draft_.port)) {
            toast(tr("The port is a number from 1 to 65535"), 2);
            return false;
        }
        if (editing_ >= 0) {
            hosts_[size_t(editing_)] = draft_;
        } else {
            hosts_.push_back(draft_);
            editing_ = int(hosts_.size()) - 1;
        }
        selected_ = editing_ + 1;
        save_soon();
        return true;
    }

    void press_button(int which) {
        if (which == 0) { // delete, on a second press
            if (confirm_ != 2) {
                confirm_ = 2;
                confirm_until_ = now() + 2500;
                haptic(Haptic::Hold);
                redraw(kit::Screen::Bottom);
                return;
            }
            confirm_ = 0;
            hosts_.erase(hosts_.begin() + editing_);
            selected_ = std::min(selected_, rows_count() - 1);
            save_soon();
            toast(tr("Host removed"));
            page_ = Page::Hosts;
            haptic(Haptic::Back);
            redraw();
            return;
        }
        if (which == 1) {
            if (!commit_draft()) {
                return;
            }
            if (!have_key()) {
                open_key_page();
                toast(tr("Make a key first"), 2);
                return;
            }
            start(Kind::AddKey, editing_);
            return;
        }
        if (commit_draft()) {
            page_ = Page::Hosts;
            keep_visible(false);
            haptic(Haptic::Save);
            toast(tr("Saved"), 1);
            redraw();
        }
    }

    void update_edit(const kit::Input& in) {
        if (field_ >= 0) {
            int r = keyboard_.update(in);
            if (r == kit::Keyboard::Done) {
                field(field_) = keyboard_.text;
                field_ = -1;
                text_input(false);
                haptic(Haptic::Select);
            } else if (r == kit::Keyboard::Cancelled) {
                field_ = -1;
                text_input(false);
                haptic(Haptic::Back);
            } else if (r == kit::Keyboard::Typed) {
                haptic(Haptic::Key);
            }
            if (r != kit::Keyboard::None) {
                redraw();
            }
            return;
        }
        const auto b = buttons();
        const int focus_count = 4 + int(b.size());
        const int before = focus_;
        if (in.pressed(kit::Button::Up)) {
            focus_ = std::max(0, focus_ - 1);
        }
        if (in.pressed(kit::Button::Down)) {
            focus_ = std::min(focus_count - 1, focus_ + 1);
        }
        if (focus_ >= 4 && in.pressed(kit::Button::Left)) {
            focus_ = std::max(4, focus_ - 1);
        }
        if (focus_ >= 4 && in.pressed(kit::Button::Right)) {
            focus_ = std::min(focus_count - 1, focus_ + 1);
        }
        if (focus_ != before) {
            haptic(Haptic::Tick);
            redraw();
        }
        if (in.pressed(kit::Button::B)) {
            page_ = Page::Hosts;
            haptic(Haptic::Back);
            redraw();
            return;
        }
        if (in.pressed(kit::Button::Start)) {
            press_button(2);
            return;
        }
        auto open_field = [&](int i) {
            field_ = i;
            keyboard_.set_text(field(i));
            keyboard_.multiline = false;
            keyboard_.max_bytes = i == 3 ? 5 : 200;
            text_input(true);
            haptic(Haptic::Open);
            redraw();
        };
        if (in.pressed(kit::Button::A)) {
            if (focus_ < 4) {
                open_field(focus_);
            } else {
                press_button(b[size_t(focus_ - 4)]);
            }
            return;
        }
        if (in.touch.tap()) {
            for (int i = 0; i < 4; i++) {
                if (field_box(i).contains(in.touch.x, in.touch.y)) {
                    focus_ = i;
                    open_field(i);
                    return;
                }
            }
            for (size_t i = 0; i < b.size(); i++) {
                if (button_box(int(i), int(b.size())).contains(in.touch.x, in.touch.y)) {
                    focus_ = 4 + int(i);
                    press_button(b[i]);
                    return;
                }
            }
            if (Box{8, 6, 120, 48}.contains(in.touch.x, in.touch.y)) {
                page_ = Page::Hosts;
                haptic(Haptic::Back);
                redraw();
            }
        }
    }

    // ---- the key page ------------------------------------------------------------------------------------------
    void open_key_page() {
        page_ = Page::Key;
        confirm_ = 0;
        fingerprint_.clear();
        if (have_key()) {
            keygen({"ssh-keygen", "-lf", key_path() + ".pub"}, &fingerprint_);
            while (!fingerprint_.empty() && (fingerprint_.back() == '\n' || fingerprint_.back() == '\r')) {
                fingerprint_.pop_back();
            }
        }
        haptic(Haptic::Open);
        redraw();
    }

    Box make_key_box() const { return Box{24, 330, 360, 64}; }

    Box back_box() const { return Box{396, 330, 220, 64}; }

    void make_key() {
        if (have_key() && confirm_ != 3) {
            confirm_ = 3;
            confirm_until_ = now() + 3000;
            haptic(Haptic::Hold);
            redraw(kit::Screen::Bottom);
            return;
        }
        confirm_ = 0;
        std::error_code ec;
        fs::create_directories(ssh_dir(), ec);
        const std::string dir = private_dir();
        mkdir(dir.c_str(), 0700);
        const std::string fresh = dir + "/new_key";
        unlink(fresh.c_str());
        unlink((fresh + ".pub").c_str());
        char host[128] = "rgds";
        gethostname(host, sizeof(host) - 1);
        const std::string comment = std::string("terminal@") + host;
        if (!keygen({"ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-C", comment, "-f", fresh}) ||
            !fs::exists(fresh + ".pub", ec)) {
            toast(tr("Could not make a key"), 3);
            return;
        }
        bool ok = kit::write_durably(key_path(), read_file(fresh)) &&
                  kit::write_durably(key_path() + ".pub", read_file(fresh + ".pub"));
        unlink(fresh.c_str());
        unlink((fresh + ".pub").c_str());
        if (!ok) {
            toast(tr("Could not save the key"), 3);
            return;
        }
        haptic(Haptic::Save);
        toast(tr("New key made"), 1);
        open_key_page();
    }

    void update_key(const kit::Input& in) {
        if (in.pressed(kit::Button::B) || (in.touch.tap() && (back_box().contains(in.touch.x, in.touch.y) ||
                                                              Box{8, 6, 120, 48}.contains(in.touch.x, in.touch.y)))) {
            page_ = Page::Hosts;
            confirm_ = 0;
            haptic(Haptic::Back);
            redraw();
            return;
        }
        if (in.pressed(kit::Button::A) || (in.touch.tap() && make_key_box().contains(in.touch.x, in.touch.y))) {
            make_key();
        }
    }

    // ---- drawing: the terminal ---------------------------------------------------------------------------------
    const Palette& palette() const {
        static const Palette dark = dark_palette(), light = light_palette();
        return look().dark ? dark : light;
    }

    Rgb colour(const term::Colour& c, bool fg) const {
        const Palette& p = palette();
        switch (c.kind) {
        case term::Colour::Default:
            return fg ? p.fg : p.bg;
        case term::Colour::Palette:
            return palette_colour(p, c.r);
        case term::Colour::Direct:
            return Rgb{c.r, c.g, c.b};
        }
        return p.fg;
    }

    void draw_glyph(kit::Canvas& c, int x, int y, int cells, uint32_t cp, Rgb fg, bool bold) {
        if (cp == ' ' || cp == 0) {
            return;
        }
        const int cw = mono_->cell_w * cells, chh = mono_->cell_h;
        if (term::draw_special(c, x, y, cw, chh, cp, fg)) {
            return;
        }
        if (cells == 1) {
            if (const uint8_t* g = mono_->glyph(cp)) {
                term::mask_px(c, x, y, g, mono_->cell_w, mono_->cell_h, fg, bold);
                return;
            }
        }
        // Not in JetBrains Mono (CJK, emoji, rare scripts): the launcher's rounded font, which has CJK families.
        std::string s;
        term::append_utf8(s, cp);
        const int size = play::Font::snap(int(std::lround(chh / scale_ * .8)));
        const int lx = int(std::lround(x / scale_)), lw = int(std::lround(cw / scale_));
        const int base = int(std::lround((y + mono_->baseline) / scale_));
        const int w = font().measure(s, size);
        font().draw(c, lx + (lw - w) / 2, base, s, size, fg);
    }

    void draw_terminal(kit::Canvas& c) {
        const Palette& p = palette();
        term::fill_px(c, 0, 0, c.pixel_w(), c.pixel_h(), p.bg);
        if (!mono_) {
            kit::text(c, font(), 320, 240, "Font missing", 24, p.fg, 0);
            return;
        }
        const int cw = mono_->cell_w, chh = mono_->cell_h;
        const auto& hist = screen_.history();
        const int hist_n = int(hist.size());
        const int first = hist_n - view_scroll_;
        for (int r = 0; r < screen_.rows(); r++) {
            const int idx = first + r;
            const term::Line& line = idx < hist_n ? hist[size_t(idx)] : screen_.line(idx - hist_n);
            const int y = origin_y_ + r * chh;
            const int n = std::min(int(line.size()), screen_.cols());
            for (int x = 0; x < n; x++) {
                const term::Cell& cell = line[size_t(x)];
                if (cell.width == 0) {
                    continue;
                }
                const auto& st = cell.style;
                term::Colour fgc = st.fg;
                if ((st.attr & term::Bold) && fgc.kind == term::Colour::Palette && fgc.r < 8) {
                    fgc.r = uint8_t(fgc.r + 8);
                }
                Rgb fg = colour(fgc, true), bg = colour(st.bg, false);
                if (st.attr & term::Inverse) {
                    std::swap(fg, bg);
                }
                if (st.attr & term::Dim) {
                    fg = play::mix(fg, bg, 110);
                }
                const int px = origin_x_ + x * cw, cells = cell.width == 2 ? 2 : 1;
                const bool is_cursor = view_scroll_ == 0 && !ended_ && screen_.cursor_visible() &&
                                       idx - hist_n == screen_.cursor_y() && x == screen_.cursor_x();
                if (is_cursor) {
                    bg = look().accent;
                    fg = kit::Look::ink_on(bg);
                }
                if (!(bg.r == p.bg.r && bg.g == p.bg.g && bg.b == p.bg.b)) {
                    term::fill_px(c, px, y, cw * cells, chh, bg);
                }
                if (!(st.attr & term::Hidden)) {
                    draw_glyph(c, px, y, cells, cell.cp, fg, (st.attr & term::Bold) != 0);
                }
                const int line_t = std::max(1, chh / 16);
                if (st.attr & term::Underline) {
                    term::fill_px(c, px, y + std::min(chh - line_t, mono_->baseline + line_t), cw * cells, line_t, fg);
                }
                if (st.attr & term::Strike) {
                    term::fill_px(c, px, y + mono_->baseline - chh / 4, cw * cells, line_t, fg);
                }
            }
        }
        // The cursor past the end of a line (or on a cell drawn above) when nothing marked it: an outline when ended.
        if (view_scroll_ > 0) {
            // Where the view is in the history: a thin bar on the right and how far back.
            const int ph = c.pixel_h(), total = hist_n + screen_.rows();
            const int bar_h = std::max(c.to_px(24), ph * screen_.rows() / std::max(1, total));
            const int bar_y = (ph - bar_h) * first / std::max(1, hist_n);
            term::fill_px(c, c.pixel_w() - c.to_px(5), bar_y, c.to_px(4), bar_h, look().accent, 200);
            const std::string label = "-" + std::to_string(view_scroll_);
            play::chip(c, look(), font(), 640 - 24 - font().measure(label, 16) - 24, 24, label, true);
        }
    }

    void draw_mono_line(kit::Canvas& c, int lx, int ly, const std::string& s, Rgb col, int max_cols = 0) {
        const term::MonoFont* f = font_for(int(std::lround(16 * scale_)));
        if (!f) {
            kit::text(c, font(), lx, ly + 16, s, 16, col);
            return;
        }
        int x = c.to_px(lx), y = c.to_px(ly), n = 0;
        size_t i = 0;
        while (i < s.size()) {
            uint32_t cp = static_cast<unsigned char>(s[i]);
            int len = cp < 0x80 ? 1 : cp < 0xE0 ? 2 : cp < 0xF0 ? 3 : 4;
            if (len > 1) {
                cp &= len == 2 ? 0x1F : len == 3 ? 0x0F : 0x07;
                for (int k = 1; k < len && i + size_t(k) < s.size(); k++) {
                    cp = (cp << 6) | (static_cast<unsigned char>(s[i + size_t(k)]) & 0x3F);
                }
            }
            i += size_t(len);
            if (max_cols && n >= max_cols) {
                break;
            }
            if (const uint8_t* g = f->glyph(cp)) {
                term::mask_px(c, x, y, g, f->cell_w, f->cell_h, col, false);
            }
            x += f->cell_w;
            n++;
        }
    }

    int mono_cols(int layout_w) {
        const term::MonoFont* f = font_for(int(std::lround(16 * scale_)));
        return f ? int(layout_w * scale_) / f->cell_w : layout_w / 10;
    }

    void draw_top_page(kit::Canvas& c) {
        const auto& L = look();
        const Palette& p = palette();
        term::fill_px(c, 0, 0, c.pixel_w(), c.pixel_h(), p.bg);
        // A prompt-like header.
        draw_mono_line(c, 32, 30, "rgds:~$ ", p.ansi[2]);
        kit::text(c, font(), 32, 112, tr("Terminal"), 36, p.fg);
        if (page_ == Page::Key) {
            kit::text(c, font(), 32, 156, tr("This handheld's key"), 24, p.ansi[6]);
            if (!have_key()) {
                kit::text(c, font(), 32, 200, tr("No key yet."), 20, p.fg);
                kit::text(c, font(), 32, 232, tr("With a key you sign in without typing a password."), 20,
                          play::mix(p.fg, p.bg, 90));
                return;
            }
            std::string pub = read_file(key_path() + ".pub");
            while (!pub.empty() && (pub.back() == '\n' || pub.back() == '\r')) {
                pub.pop_back();
            }
            const int cols = mono_cols(576);
            int y = 180;
            for (size_t i = 0; i < pub.size() && y < 400; i += size_t(cols), y += 22) {
                draw_mono_line(c, 32, y, pub.substr(i, size_t(cols)), p.fg);
            }
            if (!fingerprint_.empty()) {
                draw_mono_line(c, 32, y + 14, fingerprint_.substr(0, size_t(cols)), play::mix(p.fg, p.bg, 100), cols);
            }
            kit::text(c, font(), 32, 456, tr("This is the public half: it is safe to share."), 16,
                      play::mix(p.fg, p.bg, 100));
            return;
        }
        // What A would do now.
        std::string what, command;
        if (page_ == Page::Edit) {
            what = draft_.title().empty() ? tr("New host") : draft_.title();
            Host h = draft_;
            command = "ssh " + (valid_port(h.port) && h.port != "22" ? "-p " + h.port + " " : "") +
                      (h.address.empty() ? "user@host" : h.target());
        } else if (selected_ == 0) {
            what = tr("This handheld");
            command = access("/bin/bash", X_OK) == 0 ? "bash -l" : "sh -l";
        } else if (selected_ <= int(hosts_.size())) {
            const Host& h = hosts_[size_t(selected_ - 1)];
            what = h.title();
            command = "ssh " + (h.port != "22" ? "-p " + h.port + " " : "") + h.target();
        } else {
            what = tr("Add a host");
            command = "ssh user@host";
        }
        kit::text(c, font(), 32, 168, font().fit(what, 28, 576), 28, L.accent);
        draw_mono_line(c, 32, 190, "$ " + command, p.fg, mono_cols(576));
        const int dim = 100;
        kit::text(c, font(), 32, 268,
                  have_key() ? tr("Your key is ready: add it to a host to sign in without a password.")
                             : tr("Sign in with the host's password, or make a key with Y."),
                  16, play::mix(p.fg, p.bg, dim));
        // The pad, as a session uses it.
        const char* pad[][2] = {{"A", "Enter"},    {"B", "Backspace"},     {"X", "Ctrl"},         {"Y", "Esc"},
                                {"SELECT", "Tab"}, {"L R", "Scroll back"}, {"START", "Text size"}};
        int y = 320;
        kit::text(c, font(), 32, y, tr("In a session"), 20, p.fg);
        y += 30;
        for (int i = 0; i < 7; i++) {
            const int col = i % 2, row = i / 2;
            const int x = 32 + col * 300, yy = y + row * 32;
            int w = kit::key_badge(c, L, font(), x, yy, pad[i][0]);
            kit::text(c, font(), x + w + 10, font().centred(16, yy), tr(pad[i][1]), 16, play::mix(p.fg, p.bg, 60));
        }
    }

    // ---- drawing: the lower panel ------------------------------------------------------------------------------
    void header(kit::Canvas& c, const std::string& title, bool back) {
        const auto& L = look();
        int x = 24;
        if (back) {
            play::raised(c, L, 8, 6, 112, 46, 14, L.panel);
            play::icon(c, L, play::Icon::Back, 34, 29, 20, L.ink);
            kit::text(c, font(), 50, font().centred(16, 29), tr("Back"), 16, L.ink);
            x = 136;
        }
        kit::text(c, font(), x, font().centred(24, 30), font().fit(title, 24, 420), 24, L.ink);
    }

    void draw_hosts(kit::Canvas& c) {
        const auto& L = look();
        play::backdrop(c, L);
        header(c, tr("Terminal"), false);
        const Box kb = key_button();
        play::raised(c, L, kb.x, kb.y, kb.w, kb.h, 14, L.panel);
        play::icon(c, L, play::Icon::Key, kb.x + 26, kb.y + kb.h / 2, 20, L.accent);
        kit::text(c, font(), kb.x + 44, font().centred(16, kb.y + kb.h / 2), tr("Your key"), 16, L.ink);
        kit::key_badge(c, L, font(), kb.x + kb.w - 20, kb.y + kb.h / 2, "Y");
        for (int i = 0; i < rows_count(); i++) {
            Box b = row_box(i);
            if (b.y + b.h < list_top - 8 || b.y > list_bottom) {
                continue;
            }
            const bool focus = i == selected_;
            play::card(c, L, b, focus);
            std::string title, sub;
            play::Icon icon = play::Icon::Controller;
            if (i == 0) {
                title = tr("This handheld");
                sub = tr("A shell on RG DS");
            } else if (i <= int(hosts_.size())) {
                const Host& h = hosts_[size_t(i - 1)];
                title = h.title();
                sub = h.line();
                icon = play::Icon::Map;
            } else {
                title = tr("Add a host");
                sub = tr("A computer, a server, a Raspberry Pi...");
                icon = play::Icon::Spark;
            }
            play::icon_badge(c, L, b.x + 10, b.y + (b.h - 44) / 2, icon, focus);
            const int text_w = (i >= 1 && i <= int(hosts_.size())) ? b.w - 176 : b.w - 90;
            kit::text(c, font(), b.x + 66, b.y + 27, font().fit(title, 20, text_w), 20, L.ink);
            kit::text(c, font(), b.x + 66, b.y + 50, font().fit(sub, 16, text_w), 16, L.muted);
            if (i >= 1 && i <= int(hosts_.size())) {
                Box e = edit_box(i);
                play::raised(c, L, e.x, e.y, e.w, e.h, 12, L.panel);
                kit::text(c, font(), e.x + e.w / 2, font().centred(16, e.y + e.h / 2), tr("Edit"), 16, L.ink, 0);
            }
        }
        // The list's edge under the header and above the hints.
        std::vector<kit::Hint> hints = {{"A", tr("Connect")}};
        if (selected_ >= 1 && selected_ <= int(hosts_.size())) {
            hints.push_back({"X", tr("Edit")});
        }
        hints.push_back({"START", tr("Text size")});
        kit::key_hints(c, L, font(), 320, 458, hints);
    }

    void draw_edit(kit::Canvas& c) {
        const auto& L = look();
        play::backdrop(c, L);
        if (field_ >= 0) {
            kit::text(c, font(), 24, 40, field_label(field_), 24, L.ink);
            static const char* hint[] = {"Anything you like: Home server", "pi.local, 192.168.1.20 or example.com",
                                         "The account on that computer", "22 unless the host says otherwise"};
            kit::text(c, font(), 24, 70, tr(hint[field_]), 16, L.muted);
            keyboard_.draw_field(c, L, font(), Box{24, 96, 592, 64}, field_label(field_));
            keyboard_.draw(c, L, font());
            return;
        }
        header(c, editing_ >= 0 ? tr("Edit host") : tr("New host"), true);
        for (int i = 0; i < 4; i++) {
            Box b = field_box(i);
            play::card(c, L, b, focus_ == i);
            kit::text(c, font(), b.x + 16, font().centred(16, b.y + b.h / 2), field_label(i), 16, L.muted);
            std::string v = i == 0 ? draft_.name : i == 1 ? draft_.address : i == 2 ? draft_.user : draft_.port;
            static const char* empty[] = {"Optional", "Needed", "Your user name there", "22"};
            const bool blank = v.empty();
            kit::text(c, font(), b.x + 170, font().centred(20, b.y + b.h / 2),
                      font().fit(blank ? tr(empty[i]) : v, 20, b.w - 186), 20, blank ? L.muted : L.ink);
        }
        const auto b = buttons();
        for (size_t i = 0; i < b.size(); i++) {
            Box bx = button_box(int(i), int(b.size()));
            const bool focus = focus_ == 4 + int(i);
            Rgb fill = b[i] == 2 ? L.accent : L.panel;
            if (b[i] == 0 && confirm_ == 2) {
                fill = Rgb{214, 64, 64};
            }
            play::raised(c, L, bx.x, bx.y, bx.w, bx.h, 14, fill);
            if (focus) {
                play::card(c, L, Box{bx.x - 3, bx.y - 3, bx.w + 6, bx.h + 6}, true, 16);
                play::raised(c, L, bx.x, bx.y, bx.w, bx.h, 14, fill);
            }
            std::string label = b[i] == 0   ? (confirm_ == 2 ? tr("Delete?") : tr("Delete"))
                                : b[i] == 1 ? tr("Add my key")
                                            : tr("Save");
            kit::text(c, font(), bx.x + bx.w / 2, font().centred(20, bx.y + bx.h / 2), font().fit(label, 20, bx.w - 16),
                      20, kit::Look::ink_on(fill), 0);
        }
        kit::key_hints(c, L, font(), 320, 458, {{"A", tr("Change")}, {"START", tr("Save")}, {"B", tr("Back")}});
    }

    void draw_key_page(kit::Canvas& c) {
        const auto& L = look();
        play::backdrop(c, L);
        header(c, tr("Your key"), true);
        Box card{24, 70, 592, 240};
        play::card(c, L, card);
        const char* lines[] = {"An SSH key lets this handheld sign in to your computers without a password.",
                               "Open a host, then Add my key: you type its password once, and never again.",
                               "The secret half never leaves the handheld."};
        int y = 108;
        for (const char* l : lines) {
            // Wrap at the card's width.
            std::string text = tr(l), lineout;
            std::istringstream words(text);
            std::string w;
            while (words >> w) {
                std::string trial = lineout;
                if (!trial.empty()) {
                    trial += ' ';
                }
                trial += w;
                if (font().measure(trial, 20) > card.w - 40) {
                    kit::text(c, font(), card.x + 20, y, lineout, 20, L.ink);
                    y += 28;
                    lineout = w;
                } else {
                    lineout = trial;
                }
            }
            kit::text(c, font(), card.x + 20, y, lineout, 20, L.ink);
            y += 40;
        }
        Box mk = make_key_box();
        Rgb fill = confirm_ == 3 ? Rgb{214, 64, 64} : L.accent;
        play::raised(c, L, mk.x, mk.y, mk.w, mk.h, 14, fill);
        std::string label = !have_key()     ? tr("Make a key")
                            : confirm_ == 3 ? tr("Replace the key?")
                                            : tr("Make a new key");
        kit::text(c, font(), mk.x + mk.w / 2, font().centred(20, mk.y + mk.h / 2), font().fit(label, 20, mk.w - 20), 20,
                  kit::Look::ink_on(fill), 0);
        Box bk = back_box();
        play::raised(c, L, bk.x, bk.y, bk.w, bk.h, 14, L.panel);
        kit::text(c, font(), bk.x + bk.w / 2, font().centred(20, bk.y + bk.h / 2), tr("Back"), 20, L.ink, 0);
        kit::key_hints(c, L, font(), 320, 458,
                       {{"A", have_key() ? tr("Make a new key") : tr("Make a key")}, {"B", tr("Back")}});
    }

    void draw_key(kit::Canvas& c, const TermKey& k, bool pressed) {
        const auto& L = look();
        bool lit = false;
        if (k.kind == KeyKind::Shift) {
            lit = shift_ != 0;
        } else if (k.kind == KeyKind::Ctrl) {
            lit = ctrl_ != 0;
        } else if (k.kind == KeyKind::Alt) {
            lit = alt_ != 0;
        } else if (k.kind == KeyKind::Symbols) {
            lit = layer_symbols_;
        }
        const bool quiet = k.kind != KeyKind::Char || k.out == " ";
        Rgb fill = lit ? L.accent : quiet ? play::mix(L.panel, L.background, 70) : L.panel;
        play::raised(c, L, k.box.x, k.box.y, k.box.w, k.box.h, 10, fill, pressed ? 1 : 0, true, true);
        const Rgb ink = kit::Look::ink_on(fill);
        const int cx = k.box.x + k.box.w / 2, cy = k.box.y + k.box.h / 2 + (pressed ? 2 : 0);
        if (k.kind == KeyKind::Special && k.label.empty()) {
            // Arrows and backspace, drawn.
            const double s = 9;
            auto arrow = [&](double dx, double dy) {
                const double px = -dy, py = dx; // a chevron pointing (dx, dy)
                kit::line(c, cx - dx * s + px * s, cy - dy * s + py * s, cx + dx * s, cy + dy * s, 3, ink);
                kit::line(c, cx - dx * s - px * s, cy - dy * s - py * s, cx + dx * s, cy + dy * s, 3, ink);
            };
            switch (k.key) {
            case term::Key::Left:
                arrow(-1, 0);
                break;
            case term::Key::Right:
                arrow(1, 0);
                break;
            case term::Key::Up:
                arrow(0, -1);
                break;
            case term::Key::Down:
                arrow(0, 1);
                break;
            default: { // backspace: a tag pointing left with a cross
                const double w = 30, h = 20, l = cx - w / 2, t = cy - h / 2;
                kit::line(c, l, cy, l + 9, t, 2.5, ink);
                kit::line(c, l + 9, t, l + w, t, 2.5, ink);
                kit::line(c, l + w, t, l + w, t + h, 2.5, ink);
                kit::line(c, l + w, t + h, l + 9, t + h, 2.5, ink);
                kit::line(c, l + 9, t + h, l, cy, 2.5, ink);
                kit::line(c, l + 13, cy - 5, l + 23, cy + 5, 2.5, ink);
                kit::line(c, l + 23, cy - 5, l + 13, cy + 5, 2.5, ink);
                break;
            }
            }
            return;
        }
        std::string label = k.label;
        if (k.kind == KeyKind::Char && shift_) {
            label = k.shifted;
        }
        if (k.kind == KeyKind::Char && k.out != k.shifted && !shift_ && k.out.size() == 1 && !std::isalpha(k.out[0])) {
            // The shifted symbol, small in the corner (1 → !), as on a real keyboard.
            kit::text(c, font(), k.box.x + k.box.w - 7, k.box.y + 19, k.shifted, 16, play::mix(ink, fill, 110), 1);
        }
        const int size = label.size() > 1 ? 16 : 24;
        kit::text(c, font(), cx, font().centred(size, cy), label, size, ink, 0);
        if ((k.kind == KeyKind::Shift && shift_ == 2) || (k.kind == KeyKind::Ctrl && ctrl_ == 2) ||
            (k.kind == KeyKind::Alt && alt_ == 2)) {
            c.fill_rect(cx - 12, k.box.y + k.box.h - 10, 24, 3, ink); // locked
        }
    }

    void draw_session(kit::Canvas& c) {
        const auto& L = look();
        play::backdrop(c, L);
        // The strip: what this is, text size, close.
        std::string title = screen_.title().empty() ? session_title_ : screen_.title();
        const Box close = strip_button(0), bigger = strip_button(1), smaller = strip_button(2);
        play::icon(c, L, kind_ == Kind::Local ? play::Icon::Controller : play::Icon::Map, 30, 30, 20, L.accent);
        kit::text(c, font(), 50, font().centred(20, 30), font().fit(title, 20, smaller.x - 62), 20, L.ink);
        // A small A and a big A; the one that can go no further is faded.
        for (int i = 0; i < 2; i++) {
            const Box b = i == 0 ? smaller : bigger;
            const bool at_end = i == 0 ? text_size_ == 0 : text_size_ == 2;
            const int size = i == 0 ? 16 : 28;
            play::raised(c, L, b.x, b.y, b.w, b.h, 12, L.panel);
            kit::text(c, font(), b.x + b.w / 2, font().centred(size, b.y + b.h / 2), "A", size,
                      at_end ? play::mix(L.ink, L.panel, 150) : L.ink, 0);
        }
        Rgb cfill = confirm_ == 1 ? Rgb{214, 64, 64} : L.panel;
        play::raised(c, L, close.x, close.y, close.w, close.h, 12, cfill);
        kit::text(c, font(), close.x + close.w / 2, font().centred(16, close.y + close.h / 2),
                  ended_          ? tr("Close")
                  : confirm_ == 1 ? tr("Close?")
                                  : tr("Close"),
                  16, kit::Look::ink_on(cfill), 0);
        if (ended_) {
            Box card{24, 90, 592, 180};
            play::card(c, L, card);
            const bool failed = kind_ != Kind::Local && pty_.exit_status() == 255;
            kit::text(c, font(), 320, 160,
                      failed                 ? tr("Could not connect")
                      : kind_ == Kind::Local ? tr("Shell closed")
                                             : tr("Connection closed"),
                      28, L.ink, 0);
            kit::text(c, font(), 320, 200, font().fit(session_title_, 20, 540), 20, L.muted, 0);
            for (int i = 0; i < 2; i++) {
                Box b = ended_button(i);
                Rgb fill = i == 0 ? L.accent : L.panel;
                play::raised(c, L, b.x, b.y, b.w, b.h, 14, fill);
                kit::text(c, font(), b.x + b.w / 2, font().centred(20, b.y + b.h / 2),
                          i == 0 ? tr("Connect again") : tr("Hosts"), 20, kit::Look::ink_on(fill), 0);
            }
            kit::key_hints(c, L, font(), 320, 458, {{"A", tr("Connect again")}, {"B", tr("Hosts")}});
            return;
        }
        for (const auto& row : layer().rows) {
            for (const auto& k : row) {
                bool pressed = false;
                for (const auto& h : held_) {
                    if (h.second.box.x == k.box.x && h.second.box.y == k.box.y) {
                        pressed = true;
                    }
                }
                draw_key(c, k, pressed);
            }
        }
    }

    struct Held {
        Box box;
        bool repeat = false;
        uint32_t next = 0;
    };

    std::vector<Host> hosts_;
    int selected_ = 0, text_size_ = 0;
    Page page_ = Page::Hosts;
    kit::Scroller list_;

    // The editor.
    Host draft_;
    int editing_ = -1, field_ = -1, focus_ = 0;
    kit::Keyboard keyboard_;

    // A session.
    term::Screen screen_{80, 30};
    term::Pty pty_;
    Kind kind_ = Kind::Local;
    int host_ = -1;
    bool ended_ = false;
    std::string session_title_, shown_title_;
    int view_scroll_ = 0, drag_scroll_ = 0;
    Layer letters_, symbols_;
    bool layer_symbols_ = false;
    int shift_ = 0, ctrl_ = 0, alt_ = 0; // 0 off, 1 for the next key, 2 locked
    uint32_t shift_at_ = 0, ctrl_at_ = 0, alt_at_ = 0;
    std::map<int64_t, Held> held_;
    bool ctrl_down_ = false, alt_down_ = false; // a desktop keyboard's

    // Confirmations: 1 close the session, 2 delete the host, 3 replace the key.
    int confirm_ = 0;
    uint32_t confirm_until_ = 0;
    std::string fingerprint_;

    // The grid.
    std::map<int, term::MonoFont> fonts_;
    const term::MonoFont* mono_ = nullptr;
    float scale_ = 1;
    int origin_x_ = 0, origin_y_ = 0;
};

// ---- self-test -----------------------------------------------------------------------------------------------------

std::string row_text(const term::Screen& s, int y) {
    std::string out;
    for (const auto& c : s.line(y)) {
        if (c.width) {
            term::append_utf8(out, c.cp);
        }
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

int self_test() {
    int failed = 0, passed = 0;
    auto check = [&](bool ok, const std::string& what) {
        if (ok) {
            passed++;
        } else {
            failed++;
            std::cout << "FAIL: " << what << "\n";
        }
    };
    {
        term::Screen s(20, 5);
        s.feed("hello\r\nworld");
        check(row_text(s, 0) == "hello" && row_text(s, 1) == "world", "text and newline");
        check(s.cursor_x() == 5 && s.cursor_y() == 1, "cursor after text");
        s.feed("\x1b[2J\x1b[3;4Hx");
        check(row_text(s, 0).empty() && row_text(s, 2) == "   x", "erase and move");
        s.feed("\x1b[6n");
        check(s.take_reply() == "\x1b[3;5R", "cursor report");
    }
    {
        term::Screen s(10, 3);
        s.feed("0123456789A");
        check(row_text(s, 0) == "0123456789" && row_text(s, 1) == "A", "autowrap");
        s.feed("\r\nB\r\nC\r\nD");
        check(s.history().size() == 2 && row_text(s, 2) == "D", "history");
    }
    {
        term::Screen s(10, 3);
        s.feed("\x1b[31;1mR\x1b[0m\x1b[38;5;200mP\x1b[48;2;1;2;3mT");
        const auto& l = s.line(0);
        check(l[0].style.fg.kind == term::Colour::Palette && l[0].style.fg.r == 1 && (l[0].style.attr & term::Bold),
              "SGR 31;1");
        check(l[1].style.fg.r == 200, "SGR 38;5");
        check(l[2].style.bg.kind == term::Colour::Direct && l[2].style.bg.b == 3, "SGR 48;2");
    }
    {
        term::Screen s(10, 3);
        s.feed("main\x1b[?1049h\x1b[Halt");
        check(s.alternate() && row_text(s, 0) == "alt", "alternate screen");
        s.feed("\x1b[?1049l");
        check(!s.alternate() && row_text(s, 0) == "main" && s.cursor_x() == 4, "back to main");
    }
    {
        term::Screen s(10, 4);
        s.feed("a\r\nb\r\nc\r\nd\x1b[2;3r\x1b[3;1H\n");
        check(row_text(s, 0) == "a" && row_text(s, 1) == "c" && row_text(s, 2).empty() && row_text(s, 3) == "d",
              "scroll region");
    }
    {
        term::Screen s(10, 2);
        s.feed("\xc3\xa9\xe6\x97\xa5x");
        const auto& l = s.line(0);
        check(l[0].cp == 0xE9 && l[1].cp == 0x65E5 && l[1].width == 2 && l[2].width == 0 && l[3].cp == 'x',
              "UTF-8 and wide");
        s.feed("\x1b(0qx\x1b(B");
        check(s.line(0)[4].cp == 0x2500 && s.line(0)[5].cp == 0x2502, "DEC line drawing");
    }
    {
        term::Screen s(10, 2);
        check(s.key(term::Key::Up) == "\x1b[A", "cursor key");
        s.feed("\x1b[?1h");
        check(s.key(term::Key::Up) == "\x1bOA", "application cursor key");
        check(s.key(term::Key::Up, term::ModCtrl) == "\x1b[1;5A", "Ctrl+Up");
        check(term::Screen::text('c', term::ModCtrl) == "\x03", "Ctrl+C");
        check(term::Screen::text('x', term::ModAlt) == "\x1bx", "Alt+x");
        check(s.key(term::Key::F10) == "\x1b[21~" && s.key(term::Key::F1) == "\x1bOP", "function keys");
    }
    {
        term::Screen s(10, 3);
        s.feed("abcdef\x1b[1;3H\x1b[2P");
        check(row_text(s, 0) == "abef", "delete characters");
        s.feed("\x1b[1;2H\x1b[K");
        check(row_text(s, 0) == "a", "erase to end of line");
        s.feed("\x1b]0;my title\x07");
        check(s.title() == "my title", "OSC title");
    }
    {
        term::Screen s(10, 5);
        s.feed("1\r\n2\r\n3\r\n4\r\n$ ");
        s.resize(12, 3);
        check(row_text(s, 2) == "$" && s.cursor_y() == 2 && s.history().size() == 2, "resize keeps the prompt");
    }
    {
        int drawn = 0;
        for (uint32_t cp = 0x2500; cp <= 0x257F; cp++) {
            drawn += *term::box_arms(cp) ? 1 : 0;
        }
        check(drawn == 125, "box drawing table");
        check(std::string(term::box_arms(0x250C)) == "0101" && std::string(term::box_arms(0x256C)) == "3333" &&
                  std::string(term::box_arms(0x2570)) == "0110",
              "box drawing arms");
    }
    std::cout << passed << " passed, " << failed << " failed\n";
    return failed ? 1 : 0;
}

} // namespace

int main(int argc, char** argv) {
    g_app_dir = program_dir(argv[0]);
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--self-test") {
            return self_test();
        }
        if (a == "--pty-test" && i + 1 < argc) {
            return TerminalApp::pty_test(argv[i + 1]);
        }
    }
    TerminalApp app;
    std::string fed;
    for (int i = 1; i + 1 < argc; i++) {
        if (std::string(argv[i]) == "--feed") {
            fed = read_file(argv[i + 1]);
        }
    }
    app.feed_text = fed;
    kit::Options options;
    options.title = "Terminal";
    options.id = "terminal";
    return kit::run(app, options, argc, argv);
}
