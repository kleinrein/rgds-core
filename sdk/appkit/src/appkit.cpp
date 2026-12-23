// SPDX-License-Identifier: GPL-3.0-or-later
// rgds-appkit's runtime: SDL loaded at run time (as the launcher does, src/platform/sdl_dynamic.hpp), two windows,
// input, the step loop that sleeps when nothing changes, toasts, flights, haptics, state and screenshots.
#include "rgds/appkit.hpp"

#include "launcher/settings.hpp"
#include "launcher/toast.hpp"
#include "platform/event_wait.hpp"
#include "platform/haptics.hpp"
#include "ui/words.hpp"

#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <dlfcn.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cctype>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <fcntl.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace fs = std::filesystem;

namespace rgds::appkit {

// ---------------------------------------------------------------------------------------------------------------
// SDL, loaded at run time: the device's own libSDL2 on RG DS OS, Homebrew's on a Mac. The pattern is
// src/platform/sdl_dynamic.hpp's, with the game controller calls the kit needs; only SDL 2.0.10 APIs.

// clang-format off
#define APPKIT_SDL(X) \
 X(Init) X(Quit) X(SetHint) X(GetError) X(GetCurrentVideoDriver) X(GetNumVideoDisplays) X(GetDisplayBounds) \
 X(CreateWindow) X(DestroyWindow) X(GetWindowID) X(SetWindowPosition) X(CreateRenderer) X(DestroyRenderer) \
 X(GetRendererOutputSize) X(CreateTexture) X(DestroyTexture) X(UpdateTexture) X(SetRenderDrawColor) X(RenderClear) \
 X(RenderCopy) X(RenderPresent) X(PollEvent) X(WaitEventTimeout) X(Delay) X(GetTicks) X(NumJoysticks) \
 X(IsGameController) X(GameControllerOpen) X(GameControllerClose) X(ShowCursor)
// The calls for sound (2026-11-30): looked up but not required; when one is missing, sound reports an error.
#define APPKIT_SDL_OPTIONAL(X) \
 X(InitSubSystem) X(OpenAudioDevice) X(CloseAudioDevice) X(PauseAudioDevice) X(GetCurrentAudioDriver) \
 X(CreateThread) X(WaitThread)
// 2026-12-01, also optional: which touchscreen a finger is on, and a pad's instance (hot-plug).
#define APPKIT_SDL_EXTRA(X) \
 X(GetNumTouchDevices) X(GetTouchDevice) X(GameControllerGetJoystick) X(JoystickInstanceID) \
 X(JoystickGetDeviceInstanceID) X(GetDisplayName)
// clang-format on

struct Sdl {
    void* handle = nullptr;
#define APPKIT_DECLARE(name) decltype(&SDL_##name) name = nullptr;
    APPKIT_SDL(APPKIT_DECLARE)
    APPKIT_SDL_OPTIONAL(APPKIT_DECLARE)
    APPKIT_SDL_EXTRA(APPKIT_DECLARE)
#undef APPKIT_DECLARE

    bool audio_calls() const { return InitSubSystem && OpenAudioDevice && CloseAudioDevice && PauseAudioDevice; }

    std::string error;

    bool load() {
        const char* custom = std::getenv("RGDS_SDL_LIBRARY");
        const char* candidates[] = {custom,
                                    "libSDL2-2.0.so.0",
                                    "libSDL2.so",
                                    "/opt/homebrew/lib/libSDL2.dylib",
                                    "/usr/local/lib/libSDL2.dylib",
                                    "libSDL2.dylib"};
        for (auto path : candidates) {
            if (path && (handle = dlopen(path, RTLD_NOW | RTLD_LOCAL))) {
                break;
            }
        }
        if (!handle) {
            error = "Cannot load SDL2. Set RGDS_SDL_LIBRARY to its full path.";
            return false;
        }
#define APPKIT_LOAD(name)                                                                                              \
    name = reinterpret_cast<decltype(name)>(dlsym(handle, "SDL_" #name));                                              \
    if (!name) {                                                                                                       \
        error = "SDL2 lacks SDL_" #name;                                                                               \
        return false;                                                                                                  \
    }
        APPKIT_SDL(APPKIT_LOAD)
#undef APPKIT_LOAD
#define APPKIT_LOAD_OPTIONAL(name) name = reinterpret_cast<decltype(name)>(dlsym(handle, "SDL_" #name));
        APPKIT_SDL_OPTIONAL(APPKIT_LOAD_OPTIONAL)
        APPKIT_SDL_EXTRA(APPKIT_LOAD_OPTIONAL)
#undef APPKIT_LOAD_OPTIONAL
        return true;
    }
};

// ---------------------------------------------------------------------------------------------------------------
// Small helpers.

namespace {

std::atomic<bool> stop_signal{false};

void on_signal(int) {
    stop_signal = true;
}

std::string env(const char* name, const std::string& fallback = "") {
    const char* v = std::getenv(name);
    return v && *v ? v : fallback;
}

int env_int(const char* name, int fallback) {
    const char* v = std::getenv(name);
    if (!v || !*v) {
        return fallback;
    }
    char* end = nullptr;
    long n = std::strtol(v, &end, 10);
    return end && !*end ? int(n) : fallback;
}

std::string executable_dir() {
#if defined(__APPLE__)
    char buffer[4096];
    uint32_t size = sizeof(buffer);
    if (_NSGetExecutablePath(buffer, &size) == 0) {
        return fs::path(buffer).parent_path().string();
    }
#else
    std::error_code ec;
    auto p = fs::read_symlink("/proc/self/exe", ec);
    if (!ec) {
        return p.parent_path().string();
    }
#endif
    return ".";
}

// The launcher's baked fonts: RGDS_FONT_DIR, the RG DS Core install ($RGDS_APP/assets/fonts), beside the program,
// or the repository the program was built in (a Mac build under build/apps).
std::string find_fonts() {
    std::vector<fs::path> tries;
    if (auto d = env("RGDS_FONT_DIR"); !d.empty()) {
        tries.emplace_back(d);
    }
    if (auto d = env("RGDS_APP"); !d.empty()) {
        tries.push_back(fs::path(d) / "assets/fonts");
    }
    fs::path here = executable_dir();
    tries.push_back(here / "fonts");
    for (fs::path p = here; !p.empty() && p != p.parent_path(); p = p.parent_path()) {
        tries.push_back(p / "assets/fonts");
    }
    for (const auto& t : tries) {
        std::error_code ec;
        if (fs::is_regular_file(t / "rounded-20.rgf", ec)) {
            return t.string();
        }
    }
    return {};
}

uint32_t crc_table[256];

void crc_init() {
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int k = 0; k < 8; k++) {
            c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        }
        crc_table[n] = c;
    }
}

uint32_t crc(const uint8_t* p, size_t n, uint32_t c = 0xFFFFFFFFu) {
    for (size_t i = 0; i < n; i++) {
        c = crc_table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    }
    return c;
}

// An RGB PNG with stored (uncompressed) deflate blocks: no zlib needed.
bool write_png(const std::string& path, const Canvas& c) {
    crc_init();
    const int w = c.pixel_w(), h = c.pixel_h();
    std::vector<uint8_t> raw;
    raw.reserve(size_t(h) * (w * 3 + 1));
    for (int y = 0; y < h; y++) {
        raw.push_back(0);
        for (int x = 0; x < w; x++) {
            const uint32_t v = c.at(x, y);
            raw.push_back(uint8_t(v));
            raw.push_back(uint8_t(v >> 8));
            raw.push_back(uint8_t(v >> 16));
        }
    }
    std::vector<uint8_t> z = {0x78, 0x01};
    uint32_t a = 1, b = 0;
    for (uint8_t v : raw) {
        a = (a + v) % 65521;
        b = (b + a) % 65521;
    }
    for (size_t at = 0; at < raw.size() || at == 0;) {
        const size_t n = std::min<size_t>(65535, raw.size() - at);
        const bool last = at + n >= raw.size();
        z.push_back(last ? 1 : 0);
        z.push_back(uint8_t(n));
        z.push_back(uint8_t(n >> 8));
        z.push_back(uint8_t(~n));
        z.push_back(uint8_t(~n >> 8));
        z.insert(z.end(), raw.begin() + long(at), raw.begin() + long(at + n));
        at += n;
        if (last) {
            break;
        }
    }
    const uint32_t adler = (b << 16) | a;
    for (int s = 24; s >= 0; s -= 8) {
        z.push_back(uint8_t(adler >> s));
    }
    std::ofstream f(path, std::ios::binary);
    if (!f) {
        return false;
    }
    auto be = [&](uint32_t v) {
        const char bytes[4] = {char(v >> 24), char(v >> 16), char(v >> 8), char(v)};
        f.write(bytes, 4);
    };
    auto chunk = [&](const char* type, const std::vector<uint8_t>& data) {
        be(uint32_t(data.size()));
        std::vector<uint8_t> all(type, type + 4);
        all.insert(all.end(), data.begin(), data.end());
        f.write(reinterpret_cast<const char*>(all.data()), std::streamsize(all.size()));
        be(crc(all.data(), all.size()) ^ 0xFFFFFFFFu);
    };
    f.write("\x89PNG\r\n\x1a\n", 8);
    std::vector<uint8_t> ihdr = {uint8_t(w >> 24),
                                 uint8_t(w >> 16),
                                 uint8_t(w >> 8),
                                 uint8_t(w),
                                 uint8_t(h >> 24),
                                 uint8_t(h >> 16),
                                 uint8_t(h >> 8),
                                 uint8_t(h),
                                 8,
                                 2,
                                 0,
                                 0,
                                 0};
    chunk("IHDR", ihdr);
    chunk("IDAT", z);
    chunk("IEND", {});
    return bool(f);
}

std::string escape(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '\\') {
            out += "\\\\";
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else {
            out += c;
        }
    }
    return out;
}

std::string unescape(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            const char n = s[++i];
            out += n == 'n' ? '\n' : n == 'r' ? '\r' : n;
        } else {
            out += s[i];
        }
    }
    return out;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------
// Store.

std::string Store::get(const std::string& key, const std::string& fallback) const {
    auto it = values.find(key);
    return it == values.end() ? fallback : it->second;
}

double Store::number(const std::string& key, double fallback) const {
    auto it = values.find(key);
    if (it == values.end()) {
        return fallback;
    }
    char* end = nullptr;
    const double v = std::strtod(it->second.c_str(), &end);
    return end && !*end && !it->second.empty() ? v : fallback;
}

long Store::integer(const std::string& key, long fallback) const {
    auto it = values.find(key);
    if (it == values.end()) {
        return fallback;
    }
    char* end = nullptr;
    const long v = std::strtol(it->second.c_str(), &end, 10);
    return end && !*end && !it->second.empty() ? v : fallback;
}

void Store::set(const std::string& key, double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.17g", value);
    values[key] = buffer;
}

std::vector<std::string> Store::list(const std::string& key) const {
    std::vector<std::string> out;
    const long n = std::clamp(integer(key + ".count", 0), 0L, 100000L);
    for (long i = 0; i < n; i++) {
        out.push_back(get(key + "." + std::to_string(i)));
    }
    return out;
}

void Store::set_list(const std::string& key, const std::vector<std::string>& items) {
    const std::string prefix = key + ".";
    for (auto it = values.begin(); it != values.end();) {
        it = it->first.rfind(prefix, 0) == 0 ? values.erase(it) : std::next(it);
    }
    values[key + ".count"] = std::to_string(items.size());
    for (size_t i = 0; i < items.size(); i++) {
        values[prefix + std::to_string(i)] = items[i];
    }
}

bool Store::read(const std::string& path) {
    values.clear();
    // A missing or empty file (a power cut between the two renames of write(), or before the card had the data) is
    // read from the copy write() kept.
    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    const std::string from = (ec || size == 0) && fs::is_regular_file(path + ".bak", ec) ? path + ".bak" : path;
    std::ifstream f(from);
    if (!f) {
        return false;
    }
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const auto eq = line.find('=');
        if (line.empty() || line[0] == '#' || eq == std::string::npos) {
            continue;
        }
        values[unescape(line.substr(0, eq))] = unescape(line.substr(eq + 1));
    }
    return true;
}

bool Store::write(const std::string& path) const {
    std::string text = "# rgds-appkit state\n";
    for (const auto& [k, v] : values) {
        std::string key = escape(k);
        // '=' cannot be in a key; it would split the line elsewhere.
        std::replace(key.begin(), key.end(), '=', '_');
        text += key + '=' + escape(v) + '\n';
    }
    return write_durably(path, text);
}

// The data on the card before the rename (the data partition is exFAT: no journal, so a rename can reach the card
// before the file's blocks do), the old file kept as .bak until the new one is in, the folder flushed after.
bool write_durably(const std::string& path, const std::string& text) {
    const std::string temporary = path + ".tmp";
    const int fd = ::open(temporary.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) {
        return false;
    }
    size_t done = 0;
    while (done < text.size()) {
        const ssize_t n = ::write(fd, text.data() + done, text.size() - done);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            ::close(fd);
            return false;
        }
        done += size_t(n);
    }
    const bool synced = ::fsync(fd) == 0;
    if (::close(fd) != 0 || !synced) {
        return false;
    }
    std::error_code ec;
    if (fs::is_regular_file(path, ec) && fs::file_size(path, ec) > 0) {
        fs::remove(path + ".bak", ec);
        fs::rename(path, path + ".bak", ec);
    }
    fs::rename(temporary, path, ec);
    if (ec) {
        return false;
    }
    const std::string folder = fs::path(path).parent_path().string();
    const int dir = ::open(folder.empty() ? "." : folder.c_str(), O_RDONLY | O_CLOEXEC);
    if (dir >= 0) {
        ::fsync(dir);
        ::close(dir);
    }
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// Drawing helpers.

const char* button_name(Button b) {
    static const char* names[] = {"A", "B", "X", "Y", "L", "R", "START", "SELECT", "UP", "DOWN", "LEFT", "RIGHT"};
    return int(b) >= 0 && int(b) < button_count ? names[int(b)] : "";
}

int text(Canvas& out, const Font& font, int x, int baseline, const std::string& s, int size, Rgb ink, int align,
         int alpha) {
    const int w = font.measure(s, size);
    const int at = align < 0 ? x : align == 0 ? x - w / 2 : x - w;
    font.draw(out, at, baseline, s, size, ink, alpha);
    return w;
}

int key_badge(Canvas& out, const Look& look, const Font& font, int x, int cy, const std::string& key) {
    // The launcher's key_badge (src/launcher/key_hints_pills.hpp): an accent pill 22 high, the name at 14 there;
    // 16 here, the smallest baked size, so the pill is 24.
    const int h = 24, tw = font.measure(key, 16), w = std::max(h, tw + 14);
    out.rounded_rect(x, cy - h / 2, w, h, h / 2, look.accent);
    out.rounded_rect(x + 4, cy - h / 2 + 2, w - 8, 7, 3, Rgb{255, 255, 255}, 56);
    font.draw(out, x + (w - tw) / 2, font.centred(16, cy), key, 16, look.on_accent);
    return w;
}

int key_hints(Canvas& out, const Look& look, const Font& font, int x, int cy, const std::vector<Hint>& hints, int align,
              int size) {
    auto group_width = [&](const std::string& keys, Canvas* c, int at) {
        std::istringstream words(keys);
        int w = 0;
        for (std::string k; words >> k;) {
            if (w) {
                w += 4;
            }
            if (c) {
                w += key_badge(*c, look, font, at + w, cy, k);
            } else {
                w += std::max(24, font.measure(k, 16) + 14);
            }
        }
        return w;
    };
    // Longer words (German, Finnish...) can make a row wider than the panel: the gaps close up first, then the
    // longest words are shortened until the row fits between 8-unit margins.
    std::vector<std::string> texts;
    for (const auto& h : hints) {
        texts.push_back(h.text);
    }
    int gap = 18, pad = 8;
    auto row_width = [&] {
        int w = 0;
        for (size_t i = 0; i < hints.size(); i++) {
            w += (i ? gap : 0) + group_width(hints[i].keys, nullptr, 0) +
                 (texts[i].empty() ? 0 : pad + font.measure(texts[i], size));
        }
        return w;
    };
    const int panel = 640, margin = 8;
    const int room = align < 0    ? panel - margin - x
                     : align == 0 ? 2 * std::min(x - margin, panel - margin - x)
                                  : x - margin;
    int width = row_width();
    if (width > room) {
        gap = 10, pad = 5, width = row_width();
    }
    for (int tries = 0; width > room && tries < 64; tries++, width = row_width()) {
        size_t longest = 0;
        for (size_t i = 1; i < texts.size(); i++) {
            if (font.measure(texts[i], size) > font.measure(texts[longest], size)) {
                longest = i;
            }
        }
        const int w = font.measure(texts[longest], size);
        if (w <= 24) {
            break;
        }
        texts[longest] = font.fit(texts[longest], size, std::max(24, w - std::max(8, width - room)));
    }
    int at = align < 0 ? x : align == 0 ? x - width / 2 : x - width;
    for (size_t i = 0; i < hints.size(); i++) {
        if (i) {
            at += gap;
        }
        at += group_width(hints[i].keys, &out, at);
        if (!texts[i].empty()) {
            at += pad;
            at += text(out, font, at, font.centred(size, cy), texts[i], size, look.muted);
        }
    }
    return width;
}

void line(Canvas& out, double x0, double y0, double x1, double y1, double thickness, Rgb c, int alpha) {
    const double k = out.scale();
    x0 *= k, y0 *= k, x1 *= k, y1 *= k;
    const double r = std::max(.5, thickness * k / 2);
    const int bx0 = int(std::floor(std::min(x0, x1) - r - 1)), bx1 = int(std::ceil(std::max(x0, x1) + r + 1));
    const int by0 = int(std::floor(std::min(y0, y1) - r - 1)), by1 = int(std::ceil(std::max(y0, y1) + r + 1));
    const double dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
    for (int y = std::max(0, by0); y <= std::min(out.pixel_h() - 1, by1); y++) {
        for (int x = std::max(0, bx0); x <= std::min(out.pixel_w() - 1, bx1); x++) {
            const double px = x + .5, py = y + .5;
            double t = len2 > 0 ? ((px - x0) * dx + (py - y0) * dy) / len2 : 0;
            t = std::clamp(t, 0.0, 1.0);
            const double ex = x0 + dx * t - px, ey = y0 + dy * t - py;
            const double d = std::sqrt(ex * ex + ey * ey) - r;
            if (d >= .5) {
                continue;
            }
            const int a = d <= -.5 ? alpha : int(alpha * (.5 - d));
            out.put_px(x, y, c, a);
        }
    }
}

void polyline(Canvas& out, const std::vector<double>& xs, const std::vector<double>& ys, double thickness, Rgb c,
              int alpha) {
    for (size_t i = 1; i < xs.size() && i < ys.size(); i++) {
        if (std::isnan(ys[i - 1]) || std::isnan(ys[i])) {
            continue;
        }
        line(out, xs[i - 1], ys[i - 1], xs[i], ys[i], thickness, c, alpha);
    }
}

double ease_out(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return 1 - (1 - t) * (1 - t) * (1 - t);
}

double ease_in_out(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return t < .5 ? 4 * t * t * t : 1 - std::pow(-2 * t + 2, 3) / 2;
}

bool approach(double& value, double target, double dt, double tau, double settle) {
    if (value == target) {
        return false;
    }
    value += (target - value) * (1 - std::exp(-dt / std::max(1e-3, tau)));
    if (std::abs(target - value) < settle) {
        value = target;
    }
    return value != target;
}

// ---------------------------------------------------------------------------------------------------------------
// Sound (2026-11-30): a small mixer in SDL's audio callback, and the microphone through a capture callback. The
// output device is opened lazily and closed audio_idle_ms after the last voice, so the speaker amplifiers power
// down while the app is quiet (on RG DS OS they stay on as long as any stream is open).

double rms_db(const std::vector<float>& samples) {
    if (samples.empty()) {
        return -120;
    }
    double sum = 0;
    for (float v : samples) {
        sum += double(v) * v;
    }
    const double rms = std::sqrt(sum / samples.size());
    return rms > 1e-6 ? std::max(-120.0, 20 * std::log10(rms)) : -120;
}

double peak_db(const std::vector<float>& samples) {
    double peak = 0;
    for (float v : samples) {
        peak = std::max(peak, double(std::abs(v)));
    }
    return peak > 1e-6 ? std::max(-120.0, 20 * std::log10(peak)) : -120;
}

Sound make_tone(double hz, double seconds, double level, double to_hz, Wave wave) {
    Sound s;
    const int n = std::max(0, int(seconds * audio_rate)), fade = audio_rate / 125;
    s.samples.resize(size_t(n));
    double phase = 0; // in cycles
    uint32_t noise = 0x12345678u;
    for (int i = 0; i < n; i++) {
        const double t = n > 1 ? double(i) / (n - 1) : 0;
        const double f = to_hz > 0 && hz > 0 ? hz * std::pow(to_hz / hz, t) : hz;
        phase += f / audio_rate;
        phase -= std::floor(phase);
        double v = 0;
        switch (wave) {
        case Wave::Sine:
            v = std::sin(2 * M_PI * phase);
            break;
        case Wave::Square:
            v = phase < .5 ? 1 : -1;
            break;
        case Wave::Triangle:
            v = phase < .5 ? 4 * phase - 1 : 3 - 4 * phase;
            break;
        case Wave::Saw:
            v = 2 * phase - 1;
            break;
        case Wave::Noise:
            noise ^= noise << 13, noise ^= noise >> 17, noise ^= noise << 5;
            v = noise / 2147483648.0 - 1;
            break;
        }
        double env = 1;
        if (i < fade) {
            env = double(i) / fade;
        }
        if (n - i < fade) {
            env = std::min(env, double(n - i) / fade);
        }
        s.samples[size_t(i)] = float(v * level * env);
    }
    return s;
}

Sound load_wav(const std::string& path) {
    Sound out;
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        return out;
    }
    std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    auto u16 = [&](size_t at) {
        return at + 2 <= d.size() ? uint32_t(d[at] | d[at + 1] << 8) : 0u;
    };
    auto u32 = [&](size_t at) {
        return at + 4 <= d.size() ? uint32_t(u16(at) | u16(at + 2) << 16) : 0u;
    };
    if (d.size() < 12 || std::memcmp(d.data(), "RIFF", 4) != 0 || std::memcmp(d.data() + 8, "WAVE", 4) != 0) {
        return out;
    }
    int format = 0, channels = 0, bits = 0;
    uint32_t rate = 0;
    size_t data_at = 0, data_size = 0;
    for (size_t at = 12; at + 8 <= d.size();) {
        const uint32_t size = u32(at + 4);
        if (std::memcmp(d.data() + at, "fmt ", 4) == 0) {
            format = int(u16(at + 8));
            channels = int(u16(at + 10));
            rate = u32(at + 12);
            bits = int(u16(at + 22));
            if (format == 0xFFFE && size >= 26) {
                format = int(u16(at + 32)); // WAVE_FORMAT_EXTENSIBLE: the sub-format
            }
        } else if (std::memcmp(d.data() + at, "data", 4) == 0) {
            data_at = at + 8;
            data_size = std::min<size_t>(size, d.size() - data_at);
        }
        at += 8 + size + (size & 1);
    }
    if (!data_at || channels < 1 || !rate || !(format == 1 || (format == 3 && bits == 32))) {
        return out;
    }
    if (format == 1 && bits != 8 && bits != 16 && bits != 24 && bits != 32) {
        return out;
    }
    const int bytes = bits / 8, keep = std::min(channels, 2);
    const size_t frames = data_size / size_t(bytes * channels);
    std::vector<float> raw(frames * size_t(keep));
    for (size_t i = 0; i < frames; i++) {
        for (int c = 0; c < keep; c++) {
            const uint8_t* p = d.data() + data_at + (i * size_t(channels) + size_t(c)) * size_t(bytes);
            float v = 0;
            if (format == 3) {
                uint32_t bitsv = uint32_t(p[0] | p[1] << 8 | p[2] << 16) | uint32_t(p[3]) << 24;
                std::memcpy(&v, &bitsv, 4);
            } else if (bits == 8) {
                v = (p[0] - 128) / 128.f;
            } else if (bits == 16) {
                v = int16_t(p[0] | p[1] << 8) / 32768.f;
            } else if (bits == 24) {
                v = (int32_t(uint32_t(p[0] << 8 | p[1] << 16 | p[2] << 24)) >> 8) / 8388608.f;
            } else {
                v = float(int32_t(uint32_t(p[0] | p[1] << 8 | p[2] << 16) | uint32_t(p[3]) << 24) / 2147483648.0);
            }
            raw[i * size_t(keep) + size_t(c)] = v;
        }
    }
    out.channels = keep;
    if (rate == uint32_t(audio_rate)) {
        out.samples = std::move(raw);
        return out;
    }
    // Linear resampling to 48000.
    const size_t n = size_t(double(frames) * audio_rate / rate);
    out.samples.resize(n * size_t(keep));
    for (size_t i = 0; i < n; i++) {
        const double at = double(i) * rate / audio_rate;
        const size_t a = std::min(frames - 1, size_t(at)), b = std::min(frames - 1, a + 1);
        const float k = float(at - double(a));
        for (int c = 0; c < keep; c++) {
            out.samples[i * size_t(keep) + size_t(c)] =
                raw[a * size_t(keep) + size_t(c)] * (1 - k) + raw[b * size_t(keep) + size_t(c)] * k;
        }
    }
    return out;
}

class Audio {
public:
    explicit Audio(Sdl& sdl) : sdl_(sdl) {}

    std::string driver() const {
        std::lock_guard<std::mutex> hold(lock_);
        return driver_;
    }

    std::string error() const {
        std::lock_guard<std::mutex> hold(lock_);
        return error_;
    }

    int play(const Sound& s, double volume, double pan, bool loop) {
        if (s.samples.empty() || (s.channels != 1 && s.channels != 2)) {
            set_error("empty sound");
            return 0;
        }
        if (!sdl_.audio_calls()) {
            set_error("this SDL has no audio devices");
            return 0;
        }
        Voice v;
        v.data = std::make_shared<const std::vector<float>>(s.samples);
        v.channels = s.channels;
        v.loop = loop;
        gains(volume, pan, v.gl, v.gr);
        int id = 0;
        {
            std::lock_guard<std::mutex> hold(lock_);
            v.id = id = next_id_++;
            if (int(voices_.size()) >= audio_voices) {
                finished_.push_back(voices_.front().id);
                voices_.erase(voices_.begin());
            }
            voices_.push_back(std::move(v));
            quiet_since_ = -1;
        }
        // The device opens on a worker thread (2026-12-01): an ALSA open (plug, dmix, the amplifiers powering up)
        // took the UI thread for tens of milliseconds on every sound after a quiet spell. The voice waits in the
        // list and starts with the device.
        open_out_async();
        return id;
    }

    void stop(int id) {
        std::lock_guard<std::mutex> hold(lock_);
        for (size_t i = 0; i < voices_.size(); i++) {
            if (voices_[i].id == id) {
                finished_.push_back(id);
                voices_.erase(voices_.begin() + long(i));
                return;
            }
        }
    }

    void stop_all() {
        std::lock_guard<std::mutex> hold(lock_);
        for (const auto& v : voices_) {
            finished_.push_back(v.id);
        }
        voices_.clear();
    }

    void set_volume(int id, double volume, double pan) {
        std::lock_guard<std::mutex> hold(lock_);
        for (auto& v : voices_) {
            if (v.id == id) {
                gains(volume, pan, v.gl, v.gr);
            }
        }
    }

    bool playing(int id) const {
        std::lock_guard<std::mutex> hold(lock_);
        for (const auto& v : voices_) {
            if (v.id == id) {
                return true;
            }
        }
        return false;
    }

    int count() const {
        std::lock_guard<std::mutex> hold(lock_);
        return int(voices_.size());
    }

    bool out_open() const { return out_ != 0; }

    // Once a step: the opener's end, voices that ended, and the idle close.
    void poll(double now_ms, std::vector<int>& finished) {
        reap();
        bool close = false;
        {
            std::lock_guard<std::mutex> hold(lock_);
            if (open_failed_) {
                // The device could not be opened: what waited for it ends now.
                open_failed_ = false;
                for (const auto& v : voices_) {
                    finished_.push_back(v.id);
                }
                voices_.clear();
            }
            finished.swap(finished_);
            finished_.clear();
            if (out_ && voices_.empty() && !opening_) {
                if (quiet_since_ < 0) {
                    quiet_since_ = now_ms;
                }
                close = now_ms - quiet_since_ >= audio_idle_ms;
            } else {
                quiet_since_ = -1;
            }
        }
        // Not under the lock: closing waits for the callback, which takes it.
        if (close) {
            close_out();
        }
    }

    // How soon poll() wants to run again (-1: no need).
    int wait_ms(double now_ms) const {
        std::lock_guard<std::mutex> hold(lock_);
        if (opening_ || open_failed_) {
            return 10;
        }
        if (!out_) {
            return finished_.empty() ? -1 : 1;
        }
        if (!voices_.empty() || !finished_.empty()) {
            return 40;
        }
        if (quiet_since_ < 0) {
            return 1;
        }
        return std::max(1, int(audio_idle_ms - (now_ms - quiet_since_)) + 1);
    }

    bool record_start() {
        if (in_) {
            return true;
        }
        join_opener(); // SDL's audio calls from one thread at a time
        if (!init()) {
            return false;
        }
        SDL_AudioSpec want{}, have{};
        want.freq = audio_rate;
        want.format = AUDIO_S16SYS;
        want.channels = 1;
        want.samples = 512;
        want.callback = &Audio::in_callback;
        want.userdata = this;
        {
            std::lock_guard<std::mutex> hold(lock_);
            captured_.clear();
            level_ = peak_ = -120;
        }
        // No SDL_GetNumAudioDevices(1) first: on ALSA it lists every device name (slow); a failed open says enough.
        in_ = sdl_.OpenAudioDevice(nullptr, 1, &want, &have, 0);
        if (!in_) {
            const char* why = sdl_.GetError();
            set_error(why && *why ? why : tr("No microphone"));
            return false;
        }
        sdl_.PauseAudioDevice(in_, 0);
        return true;
    }

    void record_stop() {
        if (in_) {
            sdl_.CloseAudioDevice(in_);
        }
        in_ = 0;
        std::lock_guard<std::mutex> hold(lock_);
        level_ = -120;
    }

    bool recording() const { return in_ != 0; }

    std::vector<float> take() {
        std::lock_guard<std::mutex> hold(lock_);
        std::vector<float> out(captured_.begin(), captured_.end());
        captured_.clear();
        return out;
    }

    double level() const {
        std::lock_guard<std::mutex> hold(lock_);
        return in_ ? level_ : -120;
    }

    double peak() const {
        std::lock_guard<std::mutex> hold(lock_);
        return peak_;
    }

    void shutdown() {
        join_opener();
        record_stop();
        close_out();
    }

private:
    struct Voice {
        int id = 0;
        std::shared_ptr<const std::vector<float>> data;
        int channels = 1;
        size_t frame = 0;
        float gl = 1, gr = 1;
        bool loop = false;
    };

    static void gains(double volume, double pan, float& gl, float& gr) {
        volume = std::clamp(volume, 0.0, 4.0), pan = std::clamp(pan, -1.0, 1.0);
        gl = float(volume * (pan > 0 ? 1 - pan : 1));
        gr = float(volume * (pan < 0 ? 1 + pan : 1));
    }

    void set_error(const std::string& e) {
        std::lock_guard<std::mutex> hold(lock_);
        error_ = e;
    }

    bool init() {
        if (inited_) {
            return true;
        }
        if (!sdl_.audio_calls()) {
            set_error("this SDL has no audio devices");
            return false;
        }
        if (sdl_.InitSubSystem(SDL_INIT_AUDIO) != 0) {
            set_error(sdl_.GetError());
            return false;
        }
        const char* d = sdl_.GetCurrentAudioDriver ? sdl_.GetCurrentAudioDriver() : nullptr;
        {
            std::lock_guard<std::mutex> hold(lock_);
            driver_ = d ? d : "";
        }
        inited_ = true;
        return true;
    }

    // Opens the output device: on the worker when SDL can make threads, otherwise here.
    void open_out_async() {
        if (out_ || opening_) {
            return;
        }
        reap();
        opening_ = true;
        if (sdl_.CreateThread && sdl_.WaitThread) {
            opener_ = sdl_.CreateThread(&Audio::opener_main, "appkit-audio-open", this);
            if (opener_) {
                return;
            }
        }
        open_out();
        opening_ = false;
    }

    static int opener_main(void* self) {
        auto* a = static_cast<Audio*>(self);
        a->open_out();
        a->opened_ = true;
        return 0;
    }

    // The worker has finished: join it (the main thread only).
    void reap() {
        if (opener_ && opened_) {
            sdl_.WaitThread(opener_, nullptr);
            opener_ = nullptr;
            opened_ = false;
            opening_ = false;
        }
    }

    void join_opener() {
        if (!opener_) {
            return;
        }
        sdl_.WaitThread(opener_, nullptr);
        opener_ = nullptr;
        opened_ = false;
        opening_ = false;
    }

    void open_out() {
        if (out_) {
            return;
        }
        if (!init()) {
            std::lock_guard<std::mutex> hold(lock_);
            open_failed_ = true;
            return;
        }
        SDL_AudioSpec want{}, have{};
        want.freq = audio_rate;
        want.format = AUDIO_S16SYS;
        want.channels = 2;
        want.samples = 1024;
        want.callback = &Audio::out_callback;
        want.userdata = this;
        const SDL_AudioDeviceID id = sdl_.OpenAudioDevice(nullptr, 0, &want, &have, 0);
        if (!id) {
            const char* why = sdl_.GetError();
            std::lock_guard<std::mutex> hold(lock_);
            error_ = why ? why : "no sound device";
            open_failed_ = true;
            return;
        }
        out_ = id;
        sdl_.PauseAudioDevice(id, 0);
    }

    void close_out() {
        if (opening_) {
            return;
        }
        if (out_) {
            sdl_.CloseAudioDevice(out_);
        }
        out_ = 0;
        std::lock_guard<std::mutex> hold(lock_);
        for (const auto& v : voices_) {
            finished_.push_back(v.id);
        }
        voices_.clear();
        quiet_since_ = -1;
    }

    static void out_callback(void* user, Uint8* stream, int len) {
        auto* a = static_cast<Audio*>(user);
        auto* out = reinterpret_cast<int16_t*>(stream);
        const int frames = len / 4;
        std::vector<float>& mix = a->mix_;
        mix.assign(size_t(frames) * 2, 0.f);
        std::lock_guard<std::mutex> hold(a->lock_);
        for (size_t i = 0; i < a->voices_.size();) {
            Voice& v = a->voices_[i];
            const std::vector<float>& d = *v.data;
            const size_t total = d.size() / size_t(v.channels);
            bool ended = false;
            for (int f = 0; f < frames; f++) {
                if (v.frame >= total) {
                    if (v.loop && total) {
                        v.frame = 0;
                    } else {
                        ended = true;
                        break;
                    }
                }
                const float l = d[v.frame * size_t(v.channels)], r = v.channels == 2 ? d[v.frame * 2 + 1] : l;
                mix[size_t(f) * 2] += l * v.gl;
                mix[size_t(f) * 2 + 1] += r * v.gr;
                v.frame++;
            }
            if (!ended && !v.loop && v.frame >= total) {
                ended = true;
            }
            if (ended) {
                a->finished_.push_back(v.id);
                a->voices_.erase(a->voices_.begin() + long(i));
            } else {
                i++;
            }
        }
        for (size_t i = 0; i < mix.size(); i++) {
            out[i] = int16_t(std::lround(std::clamp(mix[i], -1.f, 1.f) * 32767));
        }
    }

    static void in_callback(void* user, Uint8* stream, int len) {
        auto* a = static_cast<Audio*>(user);
        const auto* in = reinterpret_cast<const int16_t*>(stream);
        const int n = len / 2;
        std::vector<float> block(size_t(std::max(0, n)));
        for (int i = 0; i < n; i++) {
            block[size_t(i)] = in[i] / 32768.f;
        }
        const double level = rms_db(block), peak = peak_db(block);
        std::lock_guard<std::mutex> hold(a->lock_);
        a->level_ = level;
        a->peak_ = std::max(a->peak_, peak);
        a->captured_.insert(a->captured_.end(), block.begin(), block.end());
        const size_t cap = size_t(audio_rate) * 60;
        if (a->captured_.size() > cap) {
            a->captured_.erase(a->captured_.begin(), a->captured_.end() - long(cap));
        }
    }

    Sdl& sdl_;
    mutable std::mutex lock_;
    std::vector<Voice> voices_;
    std::vector<int> finished_;
    std::vector<float> mix_;
    std::deque<float> captured_;
    std::string error_, driver_;
    double level_ = -120, peak_ = -120, quiet_since_ = -1;
    std::atomic<SDL_AudioDeviceID> out_{0};
    SDL_AudioDeviceID in_ = 0;
    SDL_Thread* opener_ = nullptr;
    std::atomic<bool> opening_{false}, opened_{false};
    bool open_failed_ = false; // under lock_
    int next_id_ = 1;
    bool inited_ = false;
};

// ---------------------------------------------------------------------------------------------------------------
// The runtime.

class Runtime {
public:
    Runtime(App& app, const Options& options) : app_(app), options_(options) {}

    static void attach(App& app, Runtime* kit) { app.kit_ = kit; }

    int run(int argc, char** argv);

    // Services.
    Look look;
    Font font;
    bool dirty_top = true, dirty_bottom = true, animate_ = false, quit_ = false;
    int wake_ms = -1;
    std::vector<int> watched_fds; // App::watch_fd (2026-12-07)
    uint32_t save_due = 0;
    bool save_pending = false, save_failed = false, closing = false;
    toast::Stack toasts;
    rgds::Haptics haptics;

    struct Active {
        Flight f;
        uint32_t start = 0;
    };

    std::vector<Active> flights;
    std::string data_dir;

    uint32_t now() const { return frames_mode_ ? virtual_now_ : sdl_.GetTicks ? sdl_.GetTicks() : 0; }

    void post_toast(const std::string& text, int severity) {
        const auto s = severity < 0 ? toast::infer(text) : toast::Severity(std::clamp(severity, 0, 3));
        toasts.post(text, s, now());
        dirty_bottom = true;
    }

    void fly(Flight f) {
        if (!look.animations || f.seconds <= 0) {
            if (f.landed) {
                f.landed();
            }
            dirty_top = dirty_bottom = true;
            return;
        }
        flights.push_back({std::move(f), now()});
        dirty_top = dirty_bottom = true;
    }

    void land_all() {
        auto pending = std::move(flights);
        flights.clear();
        for (auto& a : pending) {
            if (a.f.landed) {
                a.f.landed();
            }
        }
    }

    // The final save (quit, SIGTERM) lands what is in the air first; a periodic one (save_soon) leaves the flights
    // alone and their landed() callbacks unrun (2026-12-01: they jumped to the end mid-air, and Home buzzed).
    void save(bool final = false) {
        if (final) {
            land_all();
            closing = true;
        }
        Store store;
        store.read(state_path());
        app_.save(store);
        if (!store.write(state_path())) {
            std::fprintf(stderr, "appkit: could not save %s\n", state_path().c_str());
            // Said once (it only went to stderr, and the work was gone at the next start), then tried again until the
            // card takes it.
            if (!final) {
                if (!save_failed) {
                    post_toast(tr("Could not save"), int(toast::Severity::Error));
                }
                save_failed = true;
                save_due = now() + 10000;
                save_pending = true;
                return;
            }
        }
        save_failed = false;
        save_pending = false;
    }

    // 2026-11-30.
    Audio audio{sdl_};
    double rumble_level = 0;
    bool text_input = false;
    play::Words tr_launcher, tr_app;
    std::string tr_language = "en-US";
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();

    double clock_ms() const {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    }

    double presented_ms(Screen s) const { return (s == Screen::Top ? top_ : bottom_).presented; }

    uint64_t presents(Screen s) const { return (s == Screen::Top ? top_ : bottom_).presents; }

    std::string tr(const std::string& english) const {
        const std::string& own = tr_app(english);
        if (&own != &english) {
            return own;
        }
        return tr_launcher(english);
    }

    bool has_top_touch() const { return top_touch_; }

    // RGDS_APPKIT_PROFILE=1: start-up milestones, written once after the first frame in the launcher's
    // rgds-launch-profile form (src/launcher/main.cpp LaunchProfile), on stderr.
    struct Profile {
        struct Mark {
            const char* stage;
            uint64_t us;
        };

        std::vector<Mark> marks;
        bool enabled = false, finished = false;
        std::chrono::steady_clock::time_point began;

        void start(std::chrono::steady_clock::time_point at) {
            const char* option = std::getenv("RGDS_APPKIT_PROFILE");
            enabled = option && std::string(option) == "1";
            began = at;
        }

        void mark(const char* stage) {
            if (!enabled || finished) {
                return;
            }
            marks.push_back({stage, uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
                                                 std::chrono::steady_clock::now() - began)
                                                 .count())});
        }

        void finish(const std::string& app) {
            if (!enabled || finished) {
                return;
            }
            mark("first-present");
            finished = true;
            std::ostringstream out;
            out << "{\"type\":\"rgds-launch-profile\",\"pid\":" << getpid() << ",\"app\":\"" << app
                << "\",\"milestones\":[";
            for (size_t i = 0; i < marks.size(); i++) {
                out << (i ? "," : "") << "{\"stage\":\"" << marks[i].stage << "\",\"elapsed_us\":" << marks[i].us
                    << ",\"panel\":-1}";
            }
            out << "]}\n";
            std::fputs(out.str().c_str(), stderr);
        }
    } profile;

private:
    struct Panel {
        SDL_Window* window = nullptr;
        SDL_Renderer* renderer = nullptr;
        SDL_Texture* texture = nullptr;
        Canvas canvas;
        bool shown = false;
        uint32_t id = 0;
        double presented = 0; // clock_ms() after the last RenderPresent
        uint64_t presents = 0;
    };

    // A test script's step: the old --press/--tap kinds, or SDL events fed through handle() as the hardware's.
    struct ScriptOp {
        int kind = 0; // 0 press NAME, 1 tap "x,y", 2 event
        std::string value;
        SDL_Event event{};
    };

    using ScriptStep = std::vector<ScriptOp>;
    void load_words(const std::string& fonts);
    Screen touch_screen(int64_t device);
    void find_top_touch();
    void pad_added(int index);
    void pad_removed(int32_t instance);
    void release_pad(Input& in);
    bool parse_script(const std::string& option, const std::string& value, std::deque<ScriptStep>& script);
    void set_pad(Input& in, PadButton b, bool down);
    void touch_sample(Input& in, Screen screen, int64_t device, int64_t finger, double x, double y, float pressure,
                      uint32_t ms, int phase);
    void touch_at(Screen screen, int x, int y, int phase);

    std::string state_path() const { return (fs::path(data_dir) / "state.ini").string(); }

    bool open_panels();
    void open_panel(Panel& p, const char* title, int display, int x, int y, int w, int h, bool fullscreen);
    void present(Panel& p);
    void handle(const SDL_Event& e, Input& in);
    void set_button(Input& in, Button b, bool down);
    void draw_toasts(Canvas& c);
    void draw_flights(Canvas& c, Screen s, uint32_t t);
    bool step_flights(uint32_t t);

    App& app_;
    Options options_;
    Sdl sdl_;
    Panel top_, bottom_;
    bool device_ = false, frames_mode_ = false;
    uint32_t virtual_now_ = 0;
    bool held_[button_count] = {};
    uint32_t repeat_at_[button_count] = {};
    bool stick_[4] = {}; // up, down, left, right from the left stick
    bool hat_[4] = {};   // the same from the D-pad
    bool keys_[4] = {};  // and the arrow keys

    // Each panel's touch (2026-12-01: the RG DS's top panel has a touchscreen too): the first finger as Input::Touch
    // (device and finger id), every finger down, and on a Mac whether the mouse button is down over its window.
    struct Pane {
        int64_t device = 0, finger = -1;
        bool mouse_down = false;
        Input::Touch touch;
        std::vector<TouchPoint> fingers;
    } panes_[2];

    Pane& pane(Screen s) { return panes_[s == Screen::Top ? 1 : 0]; }

    std::map<int64_t, Screen> touch_screens_; // SDL touch device id -> panel
    std::string bottom_touch_;                // realpath of RGDS_TOUCH_DEV
    bool top_touch_ = false, script_top_ = false;
    std::map<int32_t, SDL_GameController*> pads_; // instance id -> handle
    double last_present_ = -1e9;                  // clock_ms() of the last step that drew
    // On the handheld the first frame a panel presents can come out black (the clear reached the panel, the canvas
    // copy did not; seen on the Plus 2026-12-01, the bottom panel of Clock), and an idle app then shows nothing
    // until a touch makes it draw again. Both panels are presented again a little after the first frame.
    int settle_left_ = 0;
    uint32_t settle_at_ = 0;
    rgds::InputWake wake_;
    // 2026-11-30: every button, the axes, every finger.
    bool pad_held_[pad_button_count] = {};
    bool pad_hat_[4] = {}, pad_keys_[4] = {};
    double axes_[6] = {}; // left x, y, right x, y, trigger l, r (-1..1, triggers 0..1)
    bool injecting_ = false;
};

namespace {
Runtime* active_runtime = nullptr;
}

void Runtime::open_panel(Panel& p, const char* title, int display, int x, int y, int w, int h, bool fullscreen) {
    Uint32 flags = SDL_WINDOW_SHOWN | (fullscreen ? SDL_WINDOW_FULLSCREEN : SDL_WINDOW_ALLOW_HIGHDPI);
    const int px = fullscreen ? int(SDL_WINDOWPOS_UNDEFINED_DISPLAY(display)) : x;
    const int py = fullscreen ? int(SDL_WINDOWPOS_UNDEFINED_DISPLAY(display)) : y;
    p.window = sdl_.CreateWindow(title, px, py, w, h, flags);
    if (!p.window) {
        std::fprintf(stderr, "appkit: window: %s\n", sdl_.GetError());
        return;
    }
    p.id = sdl_.GetWindowID(p.window);
    p.renderer = sdl_.CreateRenderer(p.window, -1, 0);
    if (!p.renderer) {
        p.renderer = sdl_.CreateRenderer(p.window, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!p.renderer) {
        std::fprintf(stderr, "appkit: renderer: %s\n", sdl_.GetError());
        return;
    }
    int ow = w, oh = h;
    if (sdl_.GetRendererOutputSize(p.renderer, &ow, &oh) != 0 || ow <= 0) {
        ow = w, oh = h;
    }
    // Laid out at 640x480 and stored at the output's own size: 1.6x on the Plus, 2x on a Retina Mac.
    p.canvas.resize(layout_w, layout_h, float(ow) / layout_w);
    p.texture = sdl_.CreateTexture(p.renderer, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING,
                                   p.canvas.pixel_w(), p.canvas.pixel_h());
    p.shown = p.texture != nullptr;
}

bool Runtime::open_panels() {
    const int pw = std::max(320, env_int("RGDS_PANEL_WIDTH", 640)),
              ph = std::max(240, env_int("RGDS_PANEL_HEIGHT", 480));
    if (device_) {
        const int displays = sdl_.GetNumVideoDisplays();
        const int top = env_int("RGDS_APP_TOP_DISPLAY", 0), bottom = env_int("RGDS_APP_BOTTOM_DISPLAY", 1);
        open_panel(top_, options_.title.c_str(), std::clamp(top, 0, std::max(0, displays - 1)), 0, 0, pw, ph, true);
        if (bottom < displays && bottom != top) {
            open_panel(bottom_, (options_.title + " (touch)").c_str(), bottom, 0, 0, pw, ph, true);
        } else {
            std::fprintf(stderr, "appkit: only %d display(s); the bottom panel is not shown\n", displays);
        }
        sdl_.ShowCursor(SDL_DISABLE);
    } else {
        // Development: two windows stacked like the open handheld (side by side when the screen is too short).
        SDL_Rect screen{0, 0, 1920, 1200};
        sdl_.GetDisplayBounds(0, &screen);
        const bool stacked = screen.h >= ph * 2 + 120;
        const int x = screen.x + std::max(0, (screen.w - (stacked ? pw : pw * 2 + 24)) / 2);
        const int y = screen.y + std::max(24, (screen.h - (stacked ? ph * 2 + 36 : ph)) / 2);
        open_panel(top_, options_.title.c_str(), 0, x, y, pw, ph, false);
        open_panel(bottom_, (options_.title + " (touch)").c_str(), 0, stacked ? x : x + pw + 24,
                   stacked ? y + ph + 36 : y, pw, ph, false);
    }
    if (!top_.shown && !bottom_.shown) {
        return false;
    }
    // Frames mode and a missing panel still draw into a canvas of the layout's size (screenshots, tests).
    if (!top_.shown) {
        top_.canvas.resize(layout_w, layout_h, bottom_.canvas.scale());
    }
    if (!bottom_.shown) {
        bottom_.canvas.resize(layout_w, layout_h, top_.canvas.scale());
    }
    return true;
}

void Runtime::present(Panel& p) {
    if (!p.shown) {
        return;
    }
    sdl_.UpdateTexture(p.texture, nullptr, p.canvas.data(), p.canvas.pixel_w() * 4);
    sdl_.SetRenderDrawColor(p.renderer, 0, 0, 0, 255);
    sdl_.RenderClear(p.renderer);
    sdl_.RenderCopy(p.renderer, p.texture, nullptr, nullptr);
    sdl_.RenderPresent(p.renderer);
    p.presented = clock_ms();
    p.presents++;
}

void Runtime::set_pad(Input& in, PadButton b, bool down) {
    const int i = int(b);
    if (down == pad_held_[i]) {
        return;
    }
    pad_held_[i] = down;
    (down ? in.pad_pressed_ : in.pad_released_)[i] = true;
}

void Runtime::touch_sample(Input& in, Screen screen, int64_t device, int64_t finger, double x, double y, float pressure,
                           uint32_t ms, int phase) {
    TouchPoint p;
    p.screen = screen;
    p.device = device;
    p.finger = finger;
    p.x = std::clamp(x, 0.0, double(layout_w - 1));
    p.y = std::clamp(y, 0.0, double(layout_h - 1));
    p.pressure = pressure;
    p.ms = ms;
    p.phase = phase;
    (screen == Screen::Top ? in.top_touches : in.touches).push_back(p);
    // A finger is its (device, id) pair: both of the RG DS's panels count their fingers alike.
    auto& fingers = pane(screen).fingers;
    auto it = std::find_if(fingers.begin(), fingers.end(),
                           [&](const TouchPoint& f) { return f.finger == finger && f.device == device; });
    if (phase == 2) {
        if (it != fingers.end()) {
            fingers.erase(it);
        }
    } else if (it != fingers.end()) {
        *it = p;
    } else if (phase == 0) {
        fingers.push_back(p);
    }
}

void Runtime::touch_at(Screen screen, int x, int y, int phase) { // 0 down, 1 move, 2 up
    Input::Touch& t = pane(screen).touch;
    x = std::clamp(x, 0, layout_w - 1), y = std::clamp(y, 0, layout_h - 1);
    if (phase == 0) {
        t = {};
        t.down = t.began = true;
        t.start_x = t.x = x;
        t.start_y = t.y = y;
    } else {
        t.x = x, t.y = y;
        if (std::abs(x - t.start_x) > Input::slop || std::abs(y - t.start_y) > Input::slop) {
            t.moved = true;
        }
        if (phase == 2) {
            t.down = false, t.ended = true;
        }
    }
}

// Which panel an SDL touch device is (2026-12-01). SDL's evdev names a touchscreen by the descriptor it opened, so
// /proc/self/fd/<id> is its /dev/input node: the bottom panel's is RGDS_TOUCH_DEV (the session finds it by its i2c
// bus; event numbers change between boots), any other is the top one. Without RGDS_TOUCH_DEV the RG DS's buses tell
// (bottom fe5e0000, top fe5c0000); anything unknown stays the bottom panel, as before. Test scripts' fingers are
// device 1 (bottom) and 2 (top, the --top-* options).
Screen Runtime::touch_screen(int64_t device) {
    if (injecting_) {
        return device == 2 ? Screen::Top : Screen::Bottom;
    }
    if (auto it = touch_screens_.find(device); it != touch_screens_.end()) {
        return it->second;
    }
    Screen s = Screen::Bottom;
#ifdef __linux__
    std::error_code ec;
    const fs::path node = fs::read_symlink("/proc/self/fd/" + std::to_string(device), ec);
    if (!ec && node.string().rfind("/dev/input/", 0) == 0) {
        if (!bottom_touch_.empty()) {
            const fs::path real = fs::canonical(node, ec);
            s = (ec ? node.string() : real.string()) == bottom_touch_ ? Screen::Bottom : Screen::Top;
        } else {
            const std::string bus = fs::canonical("/sys/class/input" / node.filename() / "device", ec).string();
            if (!ec && bus.find("fe5c0000.i2c") != std::string::npos) {
                s = Screen::Top;
            }
        }
    }
#endif
    touch_screens_[device] = s;
    return s;
}

void Runtime::find_top_touch() {
    if (!device_) {
        top_touch_ = true; // a Mac's top window, the tests' --top-* scripts
        return;
    }
    if (!sdl_.GetNumTouchDevices || !sdl_.GetTouchDevice) {
        return;
    }
    for (int i = 0; i < sdl_.GetNumTouchDevices(); i++) {
        if (touch_screen(int64_t(sdl_.GetTouchDevice(i))) == Screen::Top) {
            top_touch_ = true;
        }
    }
}

// Pads come and go (2026-12-01): each kept by its instance id, a removed one closed and everything it held let go
// (a pad pulled out with the D-pad down repeated it for ever).
void Runtime::pad_added(int index) {
    if (!sdl_.IsGameController(index)) {
        return;
    }
    int32_t instance = sdl_.JoystickGetDeviceInstanceID ? sdl_.JoystickGetDeviceInstanceID(index) : -1;
    if (instance >= 0 && pads_.count(instance)) {
        return; // opened at start, its ADDED event comes too
    }
    SDL_GameController* c = sdl_.GameControllerOpen(index);
    if (!c) {
        return;
    }
    if (instance < 0 && sdl_.GameControllerGetJoystick && sdl_.JoystickInstanceID) {
        instance = sdl_.JoystickInstanceID(sdl_.GameControllerGetJoystick(c));
    }
    if (pads_.count(instance)) {
        sdl_.GameControllerClose(c); // SDL counts opens: this one only drops the count again
        return;
    }
    pads_[instance] = c;
#ifdef __linux__
    if (device_) {
        wake_.open_all(); // the new pad wakes the idle wait too
    }
#endif
}

void Runtime::pad_removed(int32_t instance) {
    if (auto it = pads_.find(instance); it != pads_.end()) {
        sdl_.GameControllerClose(it->second);
        pads_.erase(it);
    }
#ifdef __linux__
    if (device_) {
        wake_.open_all();
    }
#endif
}

void Runtime::release_pad(Input& in) {
    for (int d = 0; d < 4; d++) {
        hat_[d] = stick_[d] = pad_hat_[d] = false;
        set_button(in, Button(int(Button::Up) + d), keys_[d]);
        set_pad(in, PadButton(int(PadButton::Up) + d), pad_keys_[d]);
    }
    for (int i = 0; i < int(Button::Up); i++) {
        set_button(in, Button(i), false);
    }
    for (int i = 0; i < pad_button_count; i++) {
        if (i < int(PadButton::Up) || i > int(PadButton::Right)) {
            set_pad(in, PadButton(i), false);
        }
    }
    for (double& a : axes_) {
        a = 0;
    }
}

void Runtime::set_button(Input& in, Button b, bool down) {
    const int i = int(b);
    if (down == held_[i]) {
        return;
    }
    held_[i] = down;
    if (down) {
        in.pressed_[i] = true;
        repeat_at_[i] = now() + 380;
    } else {
        in.released_[i] = true;
    }
    in.buttons_used = true;
}

void Runtime::handle(const SDL_Event& e, Input& in) {
    {
        // The raw hook first, and every button, axis and finger kept as it is (2026-11-30).
        RawEvent r;
        r.type = e.type;
        r.ms = e.common.timestamp;
        r.injected = injecting_;
        r.sdl = &e;
        switch (e.type) {
        case SDL_CONTROLLERBUTTONDOWN:
        case SDL_CONTROLLERBUTTONUP:
            r.device = e.cbutton.which, r.code = e.cbutton.button, r.value = e.cbutton.state;
            break;
        case SDL_CONTROLLERAXISMOTION:
            r.device = e.caxis.which, r.code = e.caxis.axis, r.value = e.caxis.value;
            break;
        case SDL_KEYDOWN:
        case SDL_KEYUP:
            r.code = e.key.keysym.sym, r.value = e.key.state;
            break;
        case SDL_FINGERDOWN:
        case SDL_FINGERMOTION:
        case SDL_FINGERUP:
            r.device = e.tfinger.fingerId, r.x = e.tfinger.x * layout_w, r.y = e.tfinger.y * layout_h;
            r.pressure = e.tfinger.pressure;
            r.value = e.type != SDL_FINGERUP;
            if (device_ || injecting_) {
                r.screen = touch_screen(int64_t(e.tfinger.touchId));
            }
            break;
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP:
            r.device = e.button.which, r.code = e.button.button, r.value = e.button.state;
            r.x = e.button.x, r.y = e.button.y;
            r.screen = e.button.windowID == top_.id ? Screen::Top : Screen::Bottom;
            break;
        case SDL_MOUSEMOTION:
            r.device = e.motion.which, r.x = e.motion.x, r.y = e.motion.y;
            r.screen = e.motion.windowID == top_.id ? Screen::Top : Screen::Bottom;
            break;
        case SDL_CONTROLLERDEVICEADDED:
        case SDL_CONTROLLERDEVICEREMOVED:
            r.device = e.cdevice.which;
            break;
        default:
            break;
        }
        app_.raw_event(r);

        switch (e.type) {
        case SDL_CONTROLLERBUTTONDOWN:
        case SDL_CONTROLLERBUTTONUP: {
            const bool down = e.type == SDL_CONTROLLERBUTTONDOWN;
            static const std::pair<int, PadButton> map[] = {
                {SDL_CONTROLLER_BUTTON_A, PadButton::A},
                {SDL_CONTROLLER_BUTTON_B, PadButton::B},
                {SDL_CONTROLLER_BUTTON_X, PadButton::X},
                {SDL_CONTROLLER_BUTTON_Y, PadButton::Y},
                {SDL_CONTROLLER_BUTTON_LEFTSHOULDER, PadButton::L},
                {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, PadButton::R},
                {SDL_CONTROLLER_BUTTON_START, PadButton::Start},
                {SDL_CONTROLLER_BUTTON_BACK, PadButton::Select},
                {SDL_CONTROLLER_BUTTON_LEFTSTICK, PadButton::L3},
                {SDL_CONTROLLER_BUTTON_RIGHTSTICK, PadButton::R3},
                {SDL_CONTROLLER_BUTTON_GUIDE, PadButton::Guide},
            };
            for (const auto& [sdl, pad] : map) {
                if (e.cbutton.button == sdl) {
                    set_pad(in, pad, down);
                }
            }
            if (e.cbutton.button >= SDL_CONTROLLER_BUTTON_DPAD_UP &&
                e.cbutton.button <= SDL_CONTROLLER_BUTTON_DPAD_RIGHT) {
                const int which = e.cbutton.button - SDL_CONTROLLER_BUTTON_DPAD_UP; // up, down, left, right
                pad_hat_[which] = down;
                set_pad(in, PadButton(int(PadButton::Up) + which), pad_hat_[which] || pad_keys_[which]);
            }
            break;
        }
        case SDL_CONTROLLERAXISMOTION: {
            const double v = std::max(-1.0, e.caxis.value / 32767.0);
            if (e.caxis.axis < 6) {
                axes_[e.caxis.axis] = v;
            }
            auto trigger = [&](PadButton b) {
                const bool on = pad_held_[int(b)] ? v > .35 : v > .5; // on past half way, off under a third
                set_pad(in, b, on);
            };
            if (e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT) {
                trigger(PadButton::L2);
            }
            if (e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) {
                trigger(PadButton::R2);
            }
            break;
        }
        case SDL_KEYDOWN:
        case SDL_KEYUP: {
            const bool down = e.type == SDL_KEYDOWN;
            switch (e.key.keysym.sym) {
            case SDLK_VOLUMEUP:
                set_pad(in, PadButton::VolumeUp, down);
                break;
            case SDLK_VOLUMEDOWN:
                set_pad(in, PadButton::VolumeDown, down);
                break;
            case SDLK_POWER:
                set_pad(in, PadButton::Power, down);
                break;
            case SDLK_AC_HOME:
                set_pad(in, PadButton::Guide, down);
                break;
            default:
                break;
            }
            if (device_) {
                break;
            }
            switch (e.key.keysym.sym) {
            case SDLK_UP:
                pad_keys_[0] = down, set_pad(in, PadButton::Up, down || pad_hat_[0]);
                break;
            case SDLK_DOWN:
                pad_keys_[1] = down, set_pad(in, PadButton::Down, down || pad_hat_[1]);
                break;
            case SDLK_LEFT:
                pad_keys_[2] = down, set_pad(in, PadButton::Left, down || pad_hat_[2]);
                break;
            case SDLK_RIGHT:
                pad_keys_[3] = down, set_pad(in, PadButton::Right, down || pad_hat_[3]);
                break;
            case SDLK_F1:
                set_pad(in, PadButton::L2, down);
                break;
            case SDLK_F2:
                set_pad(in, PadButton::R2, down);
                break;
            case SDLK_F3:
                set_pad(in, PadButton::L3, down);
                break;
            case SDLK_F4:
                set_pad(in, PadButton::R3, down);
                break;
            case SDLK_F5:
                set_pad(in, PadButton::Guide, down);
                break;
            default:
                if (text_input) {
                    break;
                }
                switch (e.key.keysym.sym) {
                case SDLK_a:
                    set_pad(in, PadButton::A, down);
                    break;
                case SDLK_b:
                    set_pad(in, PadButton::B, down);
                    break;
                case SDLK_x:
                    set_pad(in, PadButton::X, down);
                    break;
                case SDLK_y:
                    set_pad(in, PadButton::Y, down);
                    break;
                case SDLK_q:
                    set_pad(in, PadButton::L, down);
                    break;
                case SDLK_w:
                    set_pad(in, PadButton::R, down);
                    break;
                case SDLK_RETURN:
                case SDLK_KP_ENTER:
                    set_pad(in, PadButton::Start, down);
                    break;
                case SDLK_TAB:
                case SDLK_RSHIFT:
                    set_pad(in, PadButton::Select, down);
                    break;
                default:
                    break;
                }
            }
            break;
        }
        case SDL_FINGERDOWN:
        case SDL_FINGERMOTION:
        case SDL_FINGERUP:
            if (device_ || injecting_) {
                touch_sample(in, r.screen, int64_t(e.tfinger.touchId), int64_t(e.tfinger.fingerId),
                             e.tfinger.x * layout_w, e.tfinger.y * layout_h,
                             e.tfinger.pressure > 0 ? e.tfinger.pressure : 1.f, e.tfinger.timestamp,
                             e.type == SDL_FINGERDOWN ? 0
                             : e.type == SDL_FINGERUP ? 2
                                                      : 1);
            }
            break;
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP:
        case SDL_MOUSEMOTION: {
            if (device_ || e.button.which == SDL_TOUCH_MOUSEID) {
                break;
            }
            const uint32_t window = e.type == SDL_MOUSEMOTION ? e.motion.windowID : e.button.windowID;
            if (window != bottom_.id && window != top_.id) {
                break;
            }
            const Screen sc = window == top_.id ? Screen::Top : Screen::Bottom;
            const bool held = pane(sc).mouse_down;
            if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
                touch_sample(in, sc, -1, -1, e.button.x, e.button.y, 1, e.button.timestamp, 0);
            } else if (e.type == SDL_MOUSEMOTION && held) {
                touch_sample(in, sc, -1, -1, e.motion.x, e.motion.y, 1, e.motion.timestamp, 1);
            } else if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT && held) {
                touch_sample(in, sc, -1, -1, e.button.x, e.button.y, 1, e.button.timestamp, 2);
            }
            break;
        }
        default:
            break;
        }
    }

    auto direction = [&](bool* source, int which, bool down) {
        source[which] = down;
        const Button b = Button(int(Button::Up) + which);
        set_button(in, b, stick_[which] || hat_[which] || keys_[which]);
    };
    switch (e.type) {
    case SDL_QUIT:
        quit_ = true;
        break;
    case SDL_WINDOWEVENT:
        if (e.window.event == SDL_WINDOWEVENT_EXPOSED || e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
            if (e.window.windowID == top_.id) {
                dirty_top = true;
            }
            if (e.window.windowID == bottom_.id) {
                dirty_bottom = true;
            }
        } else if (e.window.event == SDL_WINDOWEVENT_CLOSE && !device_) {
            quit_ = true;
        }
        break;
    case SDL_CONTROLLERDEVICEADDED:
        pad_added(e.cdevice.which);
        break;
    case SDL_CONTROLLERDEVICEREMOVED:
        pad_removed(e.cdevice.which);
        release_pad(in);
        break;
    case SDL_CONTROLLERBUTTONDOWN:
    case SDL_CONTROLLERBUTTONUP: {
        const bool down = e.type == SDL_CONTROLLERBUTTONDOWN;
        switch (e.cbutton.button) {
        case SDL_CONTROLLER_BUTTON_A:
            set_button(in, Button::A, down);
            break;
        case SDL_CONTROLLER_BUTTON_B:
            set_button(in, Button::B, down);
            break;
        case SDL_CONTROLLER_BUTTON_X:
            set_button(in, Button::X, down);
            break;
        case SDL_CONTROLLER_BUTTON_Y:
            set_button(in, Button::Y, down);
            break;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:
            set_button(in, Button::L, down);
            break;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:
            set_button(in, Button::R, down);
            break;
        case SDL_CONTROLLER_BUTTON_START:
            set_button(in, Button::Start, down);
            break;
        case SDL_CONTROLLER_BUTTON_BACK:
            set_button(in, Button::Select, down);
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_UP:
            direction(hat_, 0, down);
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
            direction(hat_, 1, down);
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
            direction(hat_, 2, down);
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
            direction(hat_, 3, down);
            break;
        default:
            break; // Guide is the system's Home
        }
        break;
    }
    case SDL_CONTROLLERAXISMOTION: {
        // The left stick is the D-pad: on past half way, off again under a third (no chatter at the edge).
        const int v = e.caxis.value;
        auto axis = [&](int negative, int positive) {
            const bool neg = stick_[negative] ? v < -11000 : v < -16000;
            const bool pos = stick_[positive] ? v > 11000 : v > 16000;
            if (neg != stick_[negative]) {
                direction(stick_, negative, neg);
            }
            if (pos != stick_[positive]) {
                direction(stick_, positive, pos);
            }
        };
        if (e.caxis.axis == SDL_CONTROLLER_AXIS_LEFTX) {
            axis(2, 3);
        } else if (e.caxis.axis == SDL_CONTROLLER_AXIS_LEFTY) {
            axis(0, 1);
        }
        break;
    }
    case SDL_KEYDOWN:
    case SDL_KEYUP: {
        if (device_) {
            break; // the pad's keys reach SDL as a keyboard too on kmsdrm; the controller has them
        }
        const bool down = e.type == SDL_KEYDOWN;
        const SDL_Keycode k = e.key.keysym.sym;
        if (text_input && k != SDLK_UP && k != SDLK_DOWN && k != SDLK_LEFT && k != SDLK_RIGHT && k != SDLK_ESCAPE) {
            // Typing (App::text_input): letters come as SDL_TEXTINPUT, Return is a new line.
            if (down && (k == SDLK_RETURN || k == SDLK_KP_ENTER)) {
                in.typed += '\n';
            } else if (down && k == SDLK_BACKSPACE) {
                in.typed += '\b';
            } else if (down && k == SDLK_DELETE) {
                in.typed += '\x7f';
            }
            if (k == SDLK_TAB) {
                set_button(in, Button::Select, down);
            }
            break;
        }
        switch (k) {
        case SDLK_UP:
            direction(keys_, 0, down);
            return;
        case SDLK_DOWN:
            direction(keys_, 1, down);
            return;
        case SDLK_LEFT:
            direction(keys_, 2, down);
            return;
        case SDLK_RIGHT:
            direction(keys_, 3, down);
            return;
        case SDLK_a:
            set_button(in, Button::A, down);
            return;
        case SDLK_b:
            set_button(in, Button::B, down);
            return;
        case SDLK_x:
            set_button(in, Button::X, down);
            return;
        case SDLK_y:
            set_button(in, Button::Y, down);
            return;
        case SDLK_q:
            set_button(in, Button::L, down);
            return;
        case SDLK_w:
            set_button(in, Button::R, down);
            return;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            set_button(in, Button::Start, down);
            return;
        case SDLK_TAB:
        case SDLK_RSHIFT:
            set_button(in, Button::Select, down);
            return;
        case SDLK_ESCAPE:
            if (down) {
                quit_ = true; // stands in for Home closing the app
            }
            return;
        default:
            break;
        }
        if (!down) {
            break;
        }
        if (k == SDLK_BACKSPACE) {
            in.typed += '\b';
        } else if (k == SDLK_DELETE) {
            in.typed += '\x7f';
        }
        break;
    }
    case SDL_TEXTINPUT:
        if (device_) {
            break;
        }
        for (const char* c = e.text.text; *c; c++) {
            if (text_input || std::strchr("abxyqwABXYQW", *c) == nullptr) {
                in.typed += *c;
            }
        }
        break;
    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP:
    case SDL_MOUSEMOTION: {
        if (device_ || e.button.which == SDL_TOUCH_MOUSEID) {
            break;
        }
        const uint32_t window = e.type == SDL_MOUSEMOTION ? e.motion.windowID : e.button.windowID;
        if (window != bottom_.id && window != top_.id) {
            break;
        }
        const Screen sc = window == top_.id ? Screen::Top : Screen::Bottom;
        Pane& pn = pane(sc);
        if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
            pn.mouse_down = true;
            touch_at(sc, e.button.x, e.button.y, 0);
        } else if (e.type == SDL_MOUSEMOTION && pn.mouse_down) {
            touch_at(sc, e.motion.x, e.motion.y, 1);
        } else if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT && pn.mouse_down) {
            pn.mouse_down = false;
            touch_at(sc, e.button.x, e.button.y, 2);
        }
        break;
    }
    case SDL_FINGERDOWN:
    case SDL_FINGERMOTION:
    case SDL_FINGERUP: {
        // On the handheld every finger comes from the bottom panel's touch screen (normalised 0..1). A Mac's
        // trackpad sends these too; there the mouse is the finger. Test scripts' fingers are taken everywhere.
        if (!device_ && !injecting_) {
            break;
        }
        const int x = int(e.tfinger.x * layout_w), y = int(e.tfinger.y * layout_h);
        const int64_t device = int64_t(e.tfinger.touchId);
        const Screen sc = touch_screen(device);
        Pane& pn = pane(sc);
        if (e.type == SDL_FINGERDOWN) {
            if (pn.finger >= 0) {
                break; // one finger a panel
            }
            pn.finger = e.tfinger.fingerId, pn.device = device;
            touch_at(sc, x, y, 0);
        } else if (e.tfinger.fingerId == pn.finger && device == pn.device) {
            touch_at(sc, x, y, e.type == SDL_FINGERUP ? 2 : 1);
            if (e.type == SDL_FINGERUP) {
                pn.finger = -1;
            }
        }
        break;
    }
    default:
        break;
    }
}

void Runtime::draw_toasts(Canvas& c) {
    // The launcher's toast cards (src/launcher/toast_screen.hpp), drawn on the bottom panel over the app.
    if (toasts.empty()) {
        return;
    }
    const uint32_t t = now();
    for (auto& card : toasts.cards) {
        card.height = 52;
    }
    toasts.layout(12);
    for (const auto& card : toasts.cards) {
        const int size = 20, w = std::clamp(font.measure(card.text, size) + 16 * 2 + 30 + 12, 240, 584);
        double y = card.shown_y, alpha = 1;
        const uint32_t age = t - card.born;
        if (toasts.animations) {
            y -= toast::enter_offset(age) * 80;
            alpha = toast::enter_alpha(age);
            if (card.left) {
                const double p = toast::leave_progress(t - card.left);
                y -= p * 30;
                alpha *= 1 - p;
            }
        }
        const int x = 320 - w / 2 + (card.nudged ? int(toast::nudge_offset(t - card.nudged)) : 0), yi = int(y);
        const int a = int(255 * std::clamp(alpha, 0.0, 1.0));
        if (a <= 0) {
            continue;
        }
        play::soft_round(c, x, yi + 4, w, card.height, 18, look.shadow(), a * (look.dark ? 90 : 40) / 255);
        c.rounded_rect(x, yi, w, card.height, 18, look.line, a);
        c.rounded_rect(x + 1, yi + 1, w - 2, card.height - 2, 17, look.panel, a);
        const Rgb hue = card.severity == toast::Severity::Success   ? Rgb{38, 166, 91}
                        : card.severity == toast::Severity::Warning ? Rgb{230, 145, 20}
                        : card.severity == toast::Severity::Error   ? Rgb{214, 58, 58}
                                                                    : look.accent;
        const int cx = x + 16 + 15, cy = yi + card.height / 2;
        play::disc(c, cx, cy, 15, hue, a);
        const Icon icon = card.severity == toast::Severity::Success ? Icon::Check
                          : card.severity == toast::Severity::Info  ? Icon::Info
                                                                    : Icon::Close;
        play::icon(c, look, icon, cx, cy, 18, Look::ink_on(hue), a);
        font.draw(c, x + 16 + 30 + 12, font.centred(20, cy), card.text, 20, look.ink, a);
    }
}

bool Runtime::step_flights(uint32_t t) {
    bool landed = false;
    for (size_t i = 0; i < flights.size();) {
        if (t - flights[i].start >= uint32_t(flights[i].f.seconds * 1000)) {
            auto done = std::move(flights[i]);
            flights.erase(flights.begin() + long(i));
            if (done.f.landed) {
                done.f.landed();
            }
            landed = true;
        } else {
            i++;
        }
    }
    return landed;
}

void Runtime::draw_flights(Canvas& c, Screen s, uint32_t t) {
    for (const auto& a : flights) {
        if (!a.f.draw) {
            continue;
        }
        const double raw = std::clamp((t - a.start) / (a.f.seconds * 1000), 0.0, 1.0);
        const double k = a.f.linear ? raw : ease_in_out(raw);
        const Box& f = a.f.from;
        const Box& to = a.f.to;
        // Centres in stage coordinates, the path bowed sideways by `arc` at its middle.
        const double fx = f.x + f.w / 2.0, fy = stage_y(a.f.from_screen, f.y) + f.h / 2.0;
        const double tx = to.x + to.w / 2.0, ty = stage_y(a.f.to_screen, to.y) + to.h / 2.0;
        const double cx = fx + (tx - fx) * k + a.f.arc * std::sin(M_PI * k);
        const double cy = fy + (ty - fy) * k;
        const double w = f.w + (to.w - f.w) * k, h = f.h + (to.h - f.h) * k;
        Box at{int(std::lround(cx - w / 2)), int(std::lround(cy - h / 2)), int(std::lround(w)), int(std::lround(h))};
        if (s == Screen::Bottom) {
            at.y -= layout_h + hinge;
        }
        if (at.y + at.h < 0 || at.y > layout_h) {
            continue;
        }
        a.f.draw(c, at, raw);
    }
}

int Runtime::run(int argc, char** argv) {
    // Arguments for tests and screenshots.
    int frames = 0, shot_step = -1;
    std::string shot;
    std::deque<ScriptStep> script; // one entry a step
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string {
            return i + 1 < argc ? argv[++i] : "";
        };
        if (a == "--frames") {
            frames = std::max(1, std::atoi(next().c_str()));
        } else if (a == "--shot") {
            shot = next();
        } else if (a == "--shot-step") {
            shot_step = std::atoi(next().c_str());
        } else if (a == "--press") {
            std::istringstream words(next());
            for (std::string w; words >> w;) {
                script.push_back({ScriptOp{0, w, {}}});
            }
        } else if (a == "--tap") {
            script.push_back({ScriptOp{1, next(), {}}});
        } else if (a == "--unplug") {
            SDL_Event e{};
            e.type = SDL_CONTROLLERDEVICEREMOVED;
            e.cdevice.which = -1;
            script.push_back({ScriptOp{2, "", e}});
        } else if (a == "--hold" || a == "--chord" || a == "--drag" || a == "--touch-hold" || a == "--fingers" ||
                   a == "--pinch" || a == "--stick" || a == "--wait" || a == "--down" || a == "--top-tap" ||
                   a == "--top-drag" || a == "--top-touch-hold" || a == "--top-fingers") {
            const std::string value = next();
            // The --top-* options are the plain ones on the top panel's touchscreen (device 2).
            script_top_ = a.rfind("--top-", 0) == 0;
            const std::string option = script_top_ ? "--" + a.substr(6) : a;
            if (!parse_script(option, value, script)) {
                std::fprintf(stderr, "appkit: %s %s: not understood, skipped\n", a.c_str(), value.c_str());
            }
            script_top_ = false;
        }
    }
    frames_mode_ = frames > 0;
    active_runtime = this;
    profile.start(started);
    profile.mark("arguments-ready");

    struct sigaction action{};
    action.sa_handler = on_signal;
    sigemptyset(&action.sa_mask);
    sigaction(SIGTERM, &action, nullptr);
    sigaction(SIGINT, &action, nullptr);

    // State first: a crash in the display code must not lose it.
    data_dir = env("RGDS_APP_DATA");
    if (data_dir.empty()) {
        data_dir = (fs::path(env("HOME", ".")) / ".rgds-apps" / options_.id).string();
    }
    std::error_code ec;
    fs::create_directories(data_dir, ec);

    // The look: the owner's theme, accent, typeface, icons and animations; light when nothing is readable.
    // preferences.ini is read once (play::load_look's fields, as it sets them, from the same Preferences).
    // The look and language are the active profile's (RGDS_PLAYER_DATA, 2026-12-03); system.ini is the device's.
    const std::string userdata = env("RGDS_DATA");
    const std::string player = env("RGDS_PLAYER_DATA").empty() ? userdata : env("RGDS_PLAYER_DATA");
    rgds::Preferences prefs;
    if (!userdata.empty()) {
        try {
            prefs = rgds::load_preferences(fs::path(player) / "preferences.ini");
        } catch (const std::exception& e) {
            std::fprintf(stderr, "appkit: appearance: %s, the defaults instead\n", e.what());
        }
        look = play::make_look(prefs.dark, prefs.accent, prefs.high_contrast);
        play::apply_world(look, prefs.world);
        prefs.use_world_look(look.material != play::Look::Material::Classic);
        look.grid = prefs.background == 1;
        look.pixel_text = prefs.pixel;
        look.rich_icons = prefs.rich_icons;
        look.animations = prefs.animations;
        look.language = prefs.language;
        try {
            const auto system = fs::path(userdata) / "system.ini";
            if (fs::exists(system)) {
                look.twelve_hour = rgds::load_system_preferences(system).time_format == 1;
            }
        } catch (const std::exception&) {}
    } else {
        look = play::make_look(false, -1, false);
    }
    if (auto theme = env("RGDS_APPKIT_THEME"); theme == "dark" || theme == "light") {
        const Look themed = play::make_look(theme == "dark", prefs.accent, prefs.high_contrast);
        const std::string language = look.language;
        look = themed;
        look.language = language;
    }
    // A forced language (previews, tests) picks the fonts (CJK) and the look's words too, not only tr().
    if (auto language = env("RGDS_APPKIT_LANGUAGE"); !language.empty()) {
        look.language = language;
    }
    profile.mark("look-loaded");
    const std::string fonts = find_fonts();
    // The atlases load on first use, each file in one read (play/src/ui/canvas.cpp): this only finds them.
    if (fonts.empty() || !font.load(fonts, look.language)) {
        std::fprintf(stderr, "appkit: no baked fonts found (set RGDS_FONT_DIR); using the pixel font\n");
        look.pixel_text = true;
    }
    font.set_pixel(look.pixel_text);
    toasts.animations = look.animations;
    haptics.set_strength(prefs.menu_haptics ? prefs.haptic_strength : 0);
    haptics.set_rumble_strength(prefs.game_rumble ? prefs.rumble_strength : 0);
    profile.mark("fonts-found");
    // The launcher's catalogue once: tr() and the look's own words (play::kit's labels) share it.
    load_words(fonts);
    look.words = &tr_launcher;
    profile.mark("words-loaded");

    {
        Store store;
        store.read(state_path());
        app_.load(store);
    }
    profile.mark("state-loaded");

    if (!sdl_.load()) {
        std::fprintf(stderr, "appkit: %s\n", sdl_.error.c_str());
        return 1;
    }
    profile.mark("sdl-library-loaded");
    // Without the lease's display numbers (the lease failed and the app opened the card itself), SDL's own order
    // puts the RG DS's bottom panel first: name the top panel's connector so it is display 0 (our SDL patch 0001).
    if (env("RGDS_APP_TOP_DISPLAY").empty() && env("RGDS_APP_BOTTOM_DISPLAY").empty()) {
        setenv("SDL_KMSDRM_FIRST", "DSI-2", 0);
    }
    if (auto touch = env("RGDS_TOUCH_DEV"); !touch.empty() && touch != "none") {
        std::error_code tec;
        const fs::path real = fs::canonical(touch, tec);
        bottom_touch_ = tec ? touch : real.string();
    }
    sdl_.SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    sdl_.SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    sdl_.SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
    sdl_.SetHint("SDL_MOUSE_FOCUS_CLICKTHROUGH", "1");
    if (sdl_.Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) != 0) {
        std::fprintf(stderr, "appkit: SDL_Init: %s\n", sdl_.GetError());
        return 1;
    }
    profile.mark("sdl-init-done");
    const char* driver = sdl_.GetCurrentVideoDriver();
    device_ = !env("RGDS_APP_TOP_DISPLAY").empty() || !env("RGDS_APP_BOTTOM_DISPLAY").empty() ||
              (driver && std::strcmp(driver, "kmsdrm") == 0);
    const bool headless = driver && std::strcmp(driver, "dummy") == 0;
    if (headless) {
        device_ = false;
    }
    if (!open_panels()) {
        std::fprintf(stderr, "appkit: no panel could be opened\n");
        sdl_.Quit();
        return 1;
    }
    profile.mark("panels-open");
    font.set_scale(top_.canvas.scale());
    for (int i = 0; i < sdl_.NumJoysticks(); i++) {
        pad_added(i);
    }
#ifdef __linux__
    if (device_) {
        wake_.open_all();
    }
#endif
    find_top_touch();
    profile.mark("input-open");

    uint32_t last = now();
    int step = 0;
    while (!quit_ && !stop_signal) {
        Input in;
        SDL_Event e;
        if (settle_left_ > 0 && int32_t(now() - settle_at_) >= 0) {
            dirty_top = dirty_bottom = true;
            settle_at_ = now() + 500;
            settle_left_--;
        }
        const bool busy =
            frames_mode_ || dirty_top || dirty_bottom || animate_ || !flights.empty() || toasts.moving(now());
        animate_ = false;
        if (busy) {
            while (sdl_.PollEvent(&e)) {
                handle(e, in);
            }
        } else {
            // Nothing moves: sleep until input, a timer the app asked for, a toast's time, a pending save or a
            // D-pad repeat. On the handheld the wait is poll(2) on the input devices, which a signal (Home's
            // SIGTERM) interrupts, so an idle app wakes only every 2 s (a pad plugged in is seen then). Elsewhere
            // SDL's own wait is not interrupted by a signal: 250 ms.
            const bool polled = device_ && wake_.available();
            int timeout = polled ? 2000 : 250;
            if (wake_ms >= 0) {
                timeout = std::min(timeout, wake_ms);
            }
            if (settle_left_ > 0) {
                timeout = std::min(timeout, std::max(1, int(int32_t(settle_at_ - now()))));
            }
            if (int w = toasts.wait_ms(now()); w >= 0) {
                timeout = std::min(timeout, w);
            }
            if (save_pending) {
                timeout = std::min(timeout, std::max(1, int(int32_t(save_due - now()))));
            }
            for (int i = int(Button::Up); i <= int(Button::Right); i++) {
                if (held_[i]) {
                    timeout = std::min(timeout, std::max(1, int(int32_t(repeat_at_[i] - now()))));
                }
            }
            if (int w = audio.wait_ms(clock_ms()); w >= 0) {
                timeout = std::min(timeout, w); // a sound's end, idle close
            }
            if (rumble_level > 0) {
                timeout = std::min(timeout, 200); // held rumble re-armed
            }
            // Held keys repeat (Input::ms): look often while a finger or a button is down, never otherwise.
            if (pane(Screen::Bottom).touch.down ||
                std::any_of(std::begin(held_), std::end(held_), [](bool h) { return h; })) {
                timeout = std::min(timeout, 35);
            }
            if (haptics.open_now()) {
                timeout = std::min(timeout, 4100); // the motor's device let go after 4 s
            }
            if (!watched_fds.empty() && !polled) {
                timeout = std::min(timeout, 8); // SDL's own wait cannot watch a descriptor: look again soon
            }
            wake_.extra = watched_fds;
            const uint32_t asleep = now();
            if (rgds::wait_ui_event(sdl_, &e, timeout, device_, wake_.available() ? &wake_ : nullptr)) {
                handle(e, in);
                while (sdl_.PollEvent(&e)) {
                    handle(e, in);
                }
            }
            if (wake_ms >= 0) {
                wake_ms = std::max(0, wake_ms - int(now() - asleep));
            }
        }
        if (wake_ms == 0) {
            wake_ms = -1;
        }

        if (frames_mode_) {
            virtual_now_ += 16;
            if (!script.empty()) {
                ScriptStep ops = std::move(script.front());
                script.pop_front();
                for (auto& op : ops) {
                    auto& value = op.value;
                    if (op.kind == 0) {
                        for (auto& ch : value) {
                            ch = char(std::toupper(static_cast<unsigned char>(ch)));
                        }
                        for (int i = 0; i < button_count; i++) {
                            if (value == button_name(Button(i))) {
                                in.pressed_[i] = in.released_[i] = in.buttons_used = true;
                            }
                        }
                        for (int i = 0; i < pad_button_count; i++) {
                            if (value == pad_button_name(PadButton(i))) {
                                in.pad_pressed_[i] = in.pad_released_[i] = true;
                            }
                        }
                    } else if (op.kind == 1) {
                        int x = 0, y = 0;
                        if (std::sscanf(value.c_str(), "%d,%d", &x, &y) == 2) {
                            in.touch.began = in.touch.ended = true;
                            in.touch.x = in.touch.start_x = x;
                            in.touch.y = in.touch.start_y = y;
                            TouchPoint p;
                            p.finger = 1, p.x = x, p.y = y, p.ms = now();
                            in.touches.push_back(p);
                            p.phase = 2;
                            in.touches.push_back(p);
                        }
                    } else {
                        op.event.common.timestamp = now();
                        injecting_ = true;
                        handle(op.event, in);
                        injecting_ = false;
                    }
                }
            }
        }
        // D-pad repeat.
        const uint32_t t = now();
        for (int i = int(Button::Up); i <= int(Button::Right); i++) {
            if (held_[i] && int32_t(t - repeat_at_[i]) >= 0) {
                in.pressed_[i] = in.buttons_used = true; // apps that look at buttons_used first missed the repeats
                repeat_at_[i] = t + 80;
            }
        }
        for (int i = 0; i < button_count; i++) {
            in.held_[i] = in.held_[i] || held_[i];
        }
        for (int i = 0; i < pad_button_count; i++) {
            in.pad_held_[i] = in.pad_held_[i] || pad_held_[i];
        }
        in.stick_x = axes_[SDL_CONTROLLER_AXIS_LEFTX], in.stick_y = axes_[SDL_CONTROLLER_AXIS_LEFTY];
        in.right_x = axes_[SDL_CONTROLLER_AXIS_RIGHTX], in.right_y = axes_[SDL_CONTROLLER_AXIS_RIGHTY];
        in.trigger_l = std::max(0.0, axes_[SDL_CONTROLLER_AXIS_TRIGGERLEFT]);
        in.trigger_r = std::max(0.0, axes_[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]);
        in.fingers = pane(Screen::Bottom).fingers;
        in.top_fingers = pane(Screen::Top).fingers;
        if (!(frames_mode_ && (in.touch.began || in.touch.ended))) {
            in.touch = pane(Screen::Bottom).touch;
            pane(Screen::Bottom).touch.began = pane(Screen::Bottom).touch.ended = false;
        }
        in.top_touch = pane(Screen::Top).touch;
        pane(Screen::Top).touch.began = pane(Screen::Top).touch.ended = false;

        in.ms = t;
        const double dt = std::clamp((t - last) / 1000.0, 0.0, .1);
        last = t;
        {
            std::vector<int> finished;
            audio.poll(clock_ms(), finished);
            for (int voice : finished) {
                app_.sound_finished(voice);
            }
        }
        if (rumble_level > 0) {
            haptics.rumble(float(rumble_level), 500);
        }
        app_.update(in, dt);
        if (step_flights(t)) {
            dirty_top = dirty_bottom = animate_ = true; // a landing usually starts a motion
        }
        if (!flights.empty()) {
            dirty_top = dirty_bottom = true;
        }
        if (toasts.tick(t)) {
            dirty_bottom = true;
        }
        toasts.glide(uint32_t(std::lround(dt * 1000))); // by the time that passed (a slow frame glides further)
        if (toasts.moving(t)) {
            dirty_bottom = true;
        }

        if (frames_mode_) {
            dirty_top = dirty_bottom = true;
        }
        // No faster than the panels (60 Hz): an app that asks for a redraw on every step without animate() spun the
        // loop as fast as the presents went (2026-12-01).
        if (!frames_mode_ && (dirty_top || dirty_bottom)) {
            const double since = clock_ms() - last_present_;
            if (since >= 0 && since < 16) {
                sdl_.Delay(uint32_t(16 - since));
            }
        }
        const bool drawing = dirty_top || dirty_bottom;
        if (dirty_top) {
            dirty_top = false;
            app_.draw_top(top_.canvas);
            app_.draw_stage(top_.canvas, Screen::Top, stage_top(Screen::Top));
            draw_flights(top_.canvas, Screen::Top, t);
            present(top_);
        }
        if (dirty_bottom) {
            dirty_bottom = false;
            app_.draw_bottom(bottom_.canvas);
            app_.draw_stage(bottom_.canvas, Screen::Bottom, stage_top(Screen::Bottom));
            draw_flights(bottom_.canvas, Screen::Bottom, t);
            draw_toasts(bottom_.canvas);
            present(bottom_);
        }
        if (drawing) {
            if (last_present_ < 0 && device_ && !frames_mode_) {
                settle_left_ = 2; // again at about +150 ms and +650 ms
                settle_at_ = now() + 150;
            }
            last_present_ = clock_ms();
            profile.finish(options_.id);
        }
        if (frames_mode_ && !shot.empty() && step + 1 == shot_step) {
            // A picture of a step in the middle (a flight on its way): the panels as drawn this step.
            write_png(shot + "-step-top.png", top_.canvas);
            write_png(shot + "-step-bottom.png", bottom_.canvas);
        }
        if (save_pending && int32_t(now() - save_due) >= 0) {
            save();
        }
        haptics.poll();

        // A frame's pace while something moves (60 Hz); the panels' own vsync is not asked for, as two windows
        // would wait for both.
        if (!frames_mode_ && (animate_ || !flights.empty() || toasts.moving(now()))) {
            const uint32_t spent = now() - t;
            if (spent < 16) {
                sdl_.Delay(16 - spent);
            }
        }
        if (frames_mode_ && ++step >= frames && script.empty() && flights.empty() && !animate_ &&
            !toasts.moving(now())) {
            break;
        }
        if (frames_mode_ && step >= frames + 600) {
            break;
        }
    }

    // Home (SIGTERM), Ctrl-C or the app's own quit: save first, within the runner's grace.
    save(true);
    if (rumble_level > 0) {
        haptics.stop();
    }
    rumble_level = 0;
    audio.shutdown();
    if (!shot.empty()) {
        app_.draw_top(top_.canvas);
        app_.draw_stage(top_.canvas, Screen::Top, stage_top(Screen::Top));
        app_.draw_bottom(bottom_.canvas);
        app_.draw_stage(bottom_.canvas, Screen::Bottom, stage_top(Screen::Bottom));
        draw_toasts(bottom_.canvas);
        write_png(shot + "-top.png", top_.canvas);
        write_png(shot + "-bottom.png", bottom_.canvas);
    }
    for (Panel* p : {&top_, &bottom_}) {
        if (p->texture) {
            sdl_.DestroyTexture(p->texture);
        }
        if (p->renderer) {
            sdl_.DestroyRenderer(p->renderer);
        }
        if (p->window) {
            sdl_.DestroyWindow(p->window);
        }
    }
    sdl_.Quit();
    active_runtime = nullptr;
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------
// App services.

const Look& App::look() const {
    return kit_->look;
}

const Font& App::font() const {
    return kit_->font;
}

void App::redraw() {
    kit_->dirty_top = kit_->dirty_bottom = true;
}

void App::redraw(Screen s) {
    (s == Screen::Top ? kit_->dirty_top : kit_->dirty_bottom) = true;
}

void App::animate() {
    kit_->animate_ = true;
}

void App::wake_in(int ms) {
    kit_->wake_ms = kit_->wake_ms < 0 ? std::max(0, ms) : std::min(kit_->wake_ms, ms);
}

void App::watch_fd(int fd) {
    auto& fds = kit_->watched_fds;
    if (fd >= 0 && std::find(fds.begin(), fds.end(), fd) == fds.end()) {
        fds.push_back(fd);
    }
}

void App::unwatch_fd(int fd) {
    if (!kit_) {
        return; // from the app's destructor, after run()
    }
    auto& fds = kit_->watched_fds;
    fds.erase(std::remove(fds.begin(), fds.end(), fd), fds.end());
}

void App::save_soon() {
    if (!kit_->save_pending) {
        kit_->save_due = kit_->now() + 2000;
    }
    kit_->save_pending = true;
}

void App::quit() {
    kit_->quit_ = true;
}

void App::toast(const std::string& text) {
    kit_->post_toast(text, -1);
}

void App::toast(const std::string& text, int severity) {
    kit_->post_toast(text, severity);
}

namespace {
// App::Haptic onto the launcher's table (src/platform/haptics.hpp), in App::Haptic's order.
const rgds::Haptic haptic_map[] = {
    rgds::Haptic::Tick,   rgds::Haptic::Key,      rgds::Haptic::Select,    rgds::Haptic::Back,
    rgds::Haptic::Error,  rgds::Haptic::Edge,     rgds::Haptic::Hold,      rgds::Haptic::Open,
    rgds::Haptic::On,     rgds::Haptic::Off,      rgds::Haptic::Favourite, rgds::Haptic::Unfavourite,
    rgds::Haptic::Launch, rgds::Haptic::Resume,   rgds::Haptic::Save,      rgds::Haptic::Load,
    rgds::Haptic::Detent, rgds::Haptic::LidClose, rgds::Haptic::Unlock,    rgds::Haptic::Notify};
static_assert(sizeof(haptic_map) / sizeof(haptic_map[0]) == size_t(App::Haptic::Count), "every App::Haptic mapped");
static_assert(size_t(App::Haptic::Count) == size_t(rgds::Haptic::Count), "the whole table");
} // namespace

void App::haptic(Haptic which) {
    if (int(which) < 0 || which >= Haptic::Count) {
        return;
    }
    kit_->haptics.play(haptic_map[int(which)]);
}

void App::haptic(Haptic which, int strength) {
    if (int(which) < 0 || which >= Haptic::Count) {
        return;
    }
    auto& h = kit_->haptics;
    const int owner = h.menu_strength();
    if (!owner) {
        return; // Menu haptics off wins
    }
    if (strength > 0) {
        h.set_strength(std::clamp(strength, 1, 100));
    }
    h.play(haptic_map[int(which)]);
    h.set_strength(owner);
}

const char* App::haptic_label(Haptic which) {
    if (int(which) < 0 || which >= Haptic::Count) {
        return "";
    }
    return rgds::haptic_labels[size_t(haptic_map[int(which)])];
}

void App::rumble(double level) {
    level = std::clamp(level, 0.0, 1.0);
    if (level <= 0 && kit_->rumble_level > 0) {
        kit_->haptics.rumble(0);
    }
    kit_->rumble_level = level;
    if (level > 0) {
        kit_->haptics.rumble(float(level), 500);
    }
}

bool App::rumbling() const {
    return kit_->rumble_level > 0;
}

int App::play_sound(const Sound& sound, double volume, double pan, bool loop) {
    return kit_->audio.play(sound, volume, pan, loop);
}

int App::play_tone(double hz, double seconds, double volume, double pan) {
    return kit_->audio.play(make_tone(hz, seconds, 1), volume, pan, false);
}

void App::stop_sound(int voice) {
    kit_->audio.stop(voice);
}

void App::stop_sounds() {
    kit_->audio.stop_all();
}

void App::set_sound_volume(int voice, double volume, double pan) {
    kit_->audio.set_volume(voice, volume, pan);
}

bool App::sound_playing(int voice) const {
    return kit_->audio.playing(voice);
}

int App::sounds_playing() const {
    return kit_->audio.count();
}

bool App::audio_open() const {
    return kit_->audio.out_open();
}

bool App::start_recording() {
    return kit_->audio.record_start();
}

void App::stop_recording() {
    kit_->audio.record_stop();
}

bool App::recording() const {
    return kit_->audio.recording();
}

std::vector<float> App::take_recording() {
    return kit_->audio.take();
}

double App::recording_level() const {
    return kit_->audio.level();
}

double App::recording_peak() const {
    return kit_->audio.peak();
}

std::string App::audio_error() const {
    return kit_->audio.error();
}

std::string App::audio_driver() const {
    return kit_->audio.driver();
}

double App::presented_ms(Screen s) const {
    return kit_->presented_ms(s);
}

uint64_t App::presents(Screen s) const {
    return kit_->presents(s);
}

double App::clock_ms() const {
    return kit_->clock_ms();
}

void App::text_input(bool on) {
    kit_->text_input = on;
}

std::string App::tr(const std::string& english) const {
    return kit_ ? kit_->tr(english) : english;
}

const std::string& App::language() const {
    return kit_->tr_language;
}

std::string tr(const std::string& english) {
    return active_runtime ? active_runtime->tr(english) : english;
}

const char* pad_button_name(PadButton b) {
    static const char* names[] = {"A",    "B",     "X",  "Y",  "L",  "R",  "START", "SELECT", "UP",   "DOWN",
                                  "LEFT", "RIGHT", "L2", "R2", "L3", "R3", "GUIDE", "VOL+",   "VOL-", "POWER"};
    static_assert(sizeof(names) / sizeof(names[0]) == size_t(PadButton::Count), "every PadButton named");
    return int(b) >= 0 && int(b) < pad_button_count ? names[int(b)] : "";
}

// The launcher's catalogue and the app's own, for tr().
void Runtime::load_words(const std::string& fonts) {
    tr_language = env("RGDS_APPKIT_LANGUAGE", look.language.empty() ? "en-US" : look.language);
    std::vector<fs::path> tries;
    if (auto d = env("RGDS_LOCALE_DIR"); !d.empty()) {
        tries.emplace_back(d);
    }
    if (auto d = env("RGDS_APP"); !d.empty()) {
        tries.push_back(fs::path(d) / "assets/locales");
    }
    if (!fonts.empty()) {
        tries.push_back(fs::path(fonts).parent_path() / "locales");
    }
    const fs::path here = executable_dir();
    for (fs::path p = here; !p.empty() && p != p.parent_path(); p = p.parent_path()) {
        tries.push_back(p / "assets/locales");
    }
    for (const auto& t : tries) {
        std::error_code ec;
        if (fs::is_regular_file(t / (tr_language + ".tsv"), ec) && tr_launcher.load(t.string(), tr_language)) {
            break;
        }
    }
    tr_app.load((here / "locales").string(), tr_language);
}

// The 2026-11-30 test-script options, as steps of synthetic SDL events (see run() in appkit.hpp).
bool Runtime::parse_script(const std::string& option, const std::string& value, std::deque<ScriptStep>& script) {
    std::vector<double> n; // the numbers in value, any separator
    {
        std::string number;
        for (size_t i = 0; i <= value.size(); i++) {
            const char c = i < value.size() ? value[i] : ' ';
            if (std::isdigit(static_cast<unsigned char>(c)) || c == '.' || (c == '-' && number.empty())) {
                number += c;
            } else if (!number.empty()) {
                n.push_back(std::atof(number.c_str()));
                number.clear();
            }
        }
    }
    auto steps_at = [&](size_t index, int fallback) {
        return n.size() > index ? std::max(1, int(n[index])) : fallback;
    };
    auto event = [](uint32_t type) {
        SDL_Event e{};
        e.type = type;
        return e;
    };
    auto button = [&](PadButton b, bool down) {
        SDL_Event e{};
        switch (b) {
        case PadButton::L2:
        case PadButton::R2:
            e = event(SDL_CONTROLLERAXISMOTION);
            e.caxis.axis = b == PadButton::L2 ? SDL_CONTROLLER_AXIS_TRIGGERLEFT : SDL_CONTROLLER_AXIS_TRIGGERRIGHT;
            e.caxis.value = down ? 32767 : 0;
            return e;
        case PadButton::VolumeUp:
        case PadButton::VolumeDown:
        case PadButton::Power:
            e = event(down ? SDL_KEYDOWN : SDL_KEYUP);
            e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
            e.key.keysym.sym = b == PadButton::VolumeUp     ? SDLK_VOLUMEUP
                               : b == PadButton::VolumeDown ? SDLK_VOLUMEDOWN
                                                            : SDLK_POWER;
            return e;
        default:
            break;
        }
        static const std::pair<PadButton, int> map[] = {
            {PadButton::A, SDL_CONTROLLER_BUTTON_A},
            {PadButton::B, SDL_CONTROLLER_BUTTON_B},
            {PadButton::X, SDL_CONTROLLER_BUTTON_X},
            {PadButton::Y, SDL_CONTROLLER_BUTTON_Y},
            {PadButton::L, SDL_CONTROLLER_BUTTON_LEFTSHOULDER},
            {PadButton::R, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER},
            {PadButton::Start, SDL_CONTROLLER_BUTTON_START},
            {PadButton::Select, SDL_CONTROLLER_BUTTON_BACK},
            {PadButton::Up, SDL_CONTROLLER_BUTTON_DPAD_UP},
            {PadButton::Down, SDL_CONTROLLER_BUTTON_DPAD_DOWN},
            {PadButton::Left, SDL_CONTROLLER_BUTTON_DPAD_LEFT},
            {PadButton::Right, SDL_CONTROLLER_BUTTON_DPAD_RIGHT},
            {PadButton::L3, SDL_CONTROLLER_BUTTON_LEFTSTICK},
            {PadButton::R3, SDL_CONTROLLER_BUTTON_RIGHTSTICK},
            {PadButton::Guide, SDL_CONTROLLER_BUTTON_GUIDE},
        };
        e = event(down ? SDL_CONTROLLERBUTTONDOWN : SDL_CONTROLLERBUTTONUP);
        e.cbutton.state = down ? SDL_PRESSED : SDL_RELEASED;
        for (const auto& [pad, sdl] : map) {
            if (pad == b) {
                e.cbutton.button = uint8_t(sdl);
            }
        }
        return e;
    };
    auto finger = [&](int64_t id, double x, double y, int phase) {
        SDL_Event e = event(phase == 0 ? SDL_FINGERDOWN : phase == 2 ? SDL_FINGERUP : SDL_FINGERMOTION);
        e.tfinger.touchId = script_top_ ? 2 : 1;
        e.tfinger.fingerId = id;
        e.tfinger.x = float(std::clamp(x, 0.0, layout_w - 1.0) / layout_w);
        e.tfinger.y = float(std::clamp(y, 0.0, layout_h - 1.0) / layout_h);
        e.tfinger.pressure = 1;
        return e;
    };
    auto axis = [&](int which, double v) {
        SDL_Event e = event(SDL_CONTROLLERAXISMOTION);
        e.caxis.axis = uint8_t(which);
        e.caxis.value = int16_t(std::lround(std::clamp(v, -1.0, 1.0) * 32767));
        return e;
    };
    auto op = [](const SDL_Event& e) {
        return ScriptOp{2, "", e};
    };
    auto parse_buttons = [&](const std::string& names, std::vector<PadButton>& out) {
        auto named = [&](std::string word) {
            for (auto& ch : word) {
                ch = char(std::toupper(static_cast<unsigned char>(ch)));
            }
            for (int b = 0; b < pad_button_count; b++) {
                if (word == pad_button_name(PadButton(b))) {
                    return b;
                }
            }
            return -1;
        };
        // Words between spaces and commas; one that is no button's name (VOL+ is) is split at its '+'.
        std::string token;
        for (size_t i = 0; i <= names.size(); i++) {
            const char c = i < names.size() ? names[i] : ' ';
            if (c != ' ' && c != ',') {
                token += c;
                continue;
            }
            if (token.empty()) {
                continue;
            }
            if (std::isdigit(static_cast<unsigned char>(token[0])) && !out.empty()) {
                break; // the step count
            }
            if (int b = named(token); b >= 0) {
                out.push_back(PadButton(b));
            } else {
                std::string word;
                for (size_t k = 0; k <= token.size(); k++) {
                    if (k < token.size() && token[k] != '+') {
                        word += token[k];
                        continue;
                    }
                    if (word.empty()) {
                        continue;
                    }
                    const int b = named(word);
                    if (b < 0) {
                        return false;
                    }
                    out.push_back(PadButton(b));
                    word.clear();
                }
            }
            token.clear();
        }
        return !out.empty();
    };
    auto trailing_steps = [&](int fallback) { // "NAME,30": the number after the last comma
        const auto comma = value.rfind(',');
        if (comma == std::string::npos) {
            return fallback;
        }
        const int v = std::atoi(value.c_str() + comma + 1);
        return v > 0 ? v : fallback;
    };

    if (option == "--wait") {
        for (int i = 0; i < steps_at(0, 1); i++) {
            script.push_back({});
        }
    } else if (option == "--down") {
        std::vector<PadButton> buttons;
        if (!parse_buttons(value, buttons)) {
            return false;
        }
        ScriptStep down;
        for (auto b : buttons) {
            down.push_back(op(button(b, true)));
        }
        script.push_back(down);
    } else if (option == "--tap") {
        // Only reached as --top-tap: a finger down and up in one step.
        if (n.size() < 2) {
            return false;
        }
        script.push_back({op(finger(1, n[0], n[1], 0)), op(finger(1, n[0], n[1], 2))});
    } else if (option == "--hold" || option == "--chord") {
        std::vector<PadButton> buttons;
        if (!parse_buttons(value, buttons)) {
            return false;
        }
        const int steps = trailing_steps(option == "--hold" ? 30 : 1);
        ScriptStep down, up;
        for (auto b : buttons) {
            down.push_back(op(button(b, true))), up.push_back(op(button(b, false)));
        }
        script.push_back(down);
        for (int i = 1; i < steps; i++) {
            script.push_back({});
        }
        script.push_back(up);
    } else if (option == "--drag") {
        if (n.size() < 4) {
            return false;
        }
        const int steps = steps_at(4, 10);
        script.push_back({op(finger(1, n[0], n[1], 0))});
        for (int i = 1; i <= steps; i++) {
            const double k = double(i) / steps;
            script.push_back({op(finger(1, n[0] + (n[2] - n[0]) * k, n[1] + (n[3] - n[1]) * k, 1))});
        }
        script.push_back({op(finger(1, n[2], n[3], 2))});
    } else if (option == "--touch-hold") {
        if (n.size() < 2) {
            return false;
        }
        const int steps = steps_at(2, 40);
        script.push_back({op(finger(1, n[0], n[1], 0))});
        for (int i = 1; i < steps; i++) {
            script.push_back({});
        }
        script.push_back({op(finger(1, n[0], n[1], 2))});
    } else if (option == "--fingers") {
        // "X,Y X,Y[,STEPS]": pairs of numbers; an odd one left at the end is the step count.
        if (n.size() < 2) {
            return false;
        }
        const size_t pairs = n.size() / 2;
        const int steps = n.size() % 2 ? std::max(1, int(n.back())) : 10;
        ScriptStep down, up;
        for (size_t i = 0; i < pairs; i++) {
            down.push_back(op(finger(int64_t(i + 1), n[i * 2], n[i * 2 + 1], 0)));
            up.push_back(op(finger(int64_t(i + 1), n[i * 2], n[i * 2 + 1], 2)));
        }
        script.push_back(down);
        for (int i = 1; i < steps; i++) {
            script.push_back({});
        }
        script.push_back(up);
    } else if (option == "--pinch") {
        if (n.size() < 4) {
            return false;
        }
        const int steps = steps_at(4, 10);
        const double cx = n[0], cy = n[1];
        auto pair = [&](double gap, int phase) {
            return ScriptStep{op(finger(1, cx - gap / 2, cy, phase)), op(finger(2, cx + gap / 2, cy, phase))};
        };
        script.push_back(pair(n[2], 0));
        for (int i = 1; i <= steps; i++) {
            script.push_back(pair(n[2] + (n[3] - n[2]) * i / steps, 1));
        }
        script.push_back(pair(n[3], 2));
    } else if (option == "--stick") {
        if (n.size() < 2) {
            return false;
        }
        const int steps = steps_at(2, 10);
        script.push_back({op(axis(SDL_CONTROLLER_AXIS_LEFTX, n[0])), op(axis(SDL_CONTROLLER_AXIS_LEFTY, n[1]))});
        for (int i = 1; i < steps; i++) {
            script.push_back({});
        }
        script.push_back({op(axis(SDL_CONTROLLER_AXIS_LEFTX, 0)), op(axis(SDL_CONTROLLER_AXIS_LEFTY, 0))});
    } else {
        return false;
    }
    return true;
}

void App::fly(Flight flight) {
    kit_->fly(std::move(flight));
}

bool App::has_top_touch() const {
    return kit_->has_top_touch();
}

bool App::flying() const {
    return !kit_->flights.empty();
}

uint32_t App::now() const {
    return kit_->now();
}

bool App::closing() const {
    return kit_->closing;
}

const std::string& App::data_dir() const {
    return kit_->data_dir;
}

int run(App& app, const Options& options, int argc, char** argv) {
    auto runtime = std::make_unique<Runtime>(app, options);
    Runtime::attach(app, runtime.get());
    const int status = runtime->run(argc, argv);
    Runtime::attach(app, nullptr);
    active_runtime = nullptr;
    return status;
}

} // namespace rgds::appkit
