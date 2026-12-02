#pragma once
#include "platform/overlay_frame.hpp"
#include "platform/volume_hud.hpp"
#include "platform/frame_stats.hpp"
#include <SDL.h>
#include <dlfcn.h>
#include <cstdlib>
#include <map>
#include <algorithm>
#include <fstream>
#include <string>
#include <mutex>
#include <chrono>
#include <array>
#include <deque>
#include <ctime>

namespace rgds {
// On the stock firmware emulators.py passes DSCore "--screen bottom": its upper window, on KMSDRM display 1, then
// shows the DS bottom screen and the lower window the top one. RG DS OS needs no swap (its display 1 is the top
// panel) and says so with RGDS_DSCORE_UNSWAPPED=1: each window shows its own screen.
inline bool dscore_screens_swapped() {
    static const bool swapped = [] {
        const char* value = std::getenv("RGDS_DSCORE_UNSWAPPED");
        return !(value && std::string(value) == "1");
    }();
    return swapped;
}

inline void* overlay_library() {
    static void* library = []() {
        const char* path = std::getenv("RGDS_SDL_LIBRARY");
        return dlopen(path ? path : "libSDL2-2.0.so.0", RTLD_NOW | RTLD_LOCAL);
    }();
    return library;
}

template <class T> T overlay_sdl(const char* name) {
    RGDS_PROFILE(sdl_lookups, 1);
    auto* library = overlay_library();
    return library ? reinterpret_cast<T>(dlsym(library, name)) : nullptr;
}

class EmulatorOverlay {
    std::mutex mutex;
    OverlayFrame frame;

    struct Textures {
        SDL_Texture* texture[2]{};
        bool straight[2]{};
        uint32_t version[2]{};
        std::vector<unsigned char> conversion;
    };

    std::map<SDL_Renderer*, Textures> textures;

    struct Gpu {
        unsigned int program = 0, texture[2]{}, buffer = 0;
        uint32_t version[2]{};
        int image = -1;
        bool vertices = false;
        std::array<void*, 39> functions{};
    };

    std::map<void*, Gpu> contexts;
    std::string capture_token;
    bool captured[2]{}, capture_active = false;
    unsigned long long capture_poll_at = 0;
    std::vector<unsigned char> composite;
    uint32_t composite_version = 0, menu_version = 0;

    // The rows and columns of each panel's pixels that carry any alpha, found
    // once per composition: a HUD alone covers a small box of the panel, and
    // the CPU blend (canvas) walks only that.
    struct Box {
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    };

    Box boxes[2]{};
    uint32_t boxes_version = ~0u;

    const Box& box(int index) {
        if (boxes_version != composite_version) {
            boxes_version = composite_version;
            for (int i = 0; i < 2; i++) {
                Box b{640, 480, 0, 0};
                if (has_panel(i)) {
                    const unsigned char* p = pixels(i);
                    for (int y = 0; y < 480; y++) {
                        const unsigned char* row = p + size_t(y) * 640 * 4;
                        int first = -1, last = -1;
                        for (int x = 0; x < 640; x++) {
                            if (row[x * 4 + 3]) {
                                if (first < 0) {
                                    first = x;
                                }
                                last = x;
                            }
                        }
                        if (first < 0) {
                            continue;
                        }
                        b.x0 = std::min(b.x0, first);
                        b.x1 = std::max(b.x1, last + 1);
                        b.y0 = std::min(b.y0, y);
                        b.y1 = y + 1;
                    }
                }
                boxes[i] = b.x1 > b.x0 && b.y1 > b.y0 ? b : Box{};
            }
        }
        return boxes[index];
    }

    bool menu_visible = false, hud_visible = false, fps_visible = false, ff_visible = false, ff_active = false;
    double fps_value = -1, drawn_fps = -1;
    bool fps_game = false;
    int volume_level = -1, drawn_volume = -1;
    unsigned long long volume_until = 0;

    // Engine notices (rgds_toast, RetroAchievements in DSCore): one at a time
    // on the lower panel, the rest waiting; none starts under the menu.
    struct Toast {
        int kind = 1, points = 0;
        std::string title, detail;
        std::string header;                // kind 3: the card's own header
        unsigned ms = 0;                   // how long it stays; 0: by kind
        unsigned long long not_before = 0; // clock() before which it waits
    };

    std::deque<Toast> toasts;
    Toast toast_now;
    bool toast_on = false, toast_visible = false, note_showing = false;
    unsigned long long toast_until = 0;
    uint32_t toast_serial = 0, drawn_toast = ~0u;
    // A screenshot's shutter: both panels flash white and fade (shot- capture tokens).
    static constexpr int flash_ms = 240;
    unsigned long long flash_start = 0;
    int drawn_flash = -1;
    bool flash_visible = false;
    std::string flashed_token;

    int flash_level() {
        if (!flash_start) {
            return -1;
        }
        const auto age = clock() - flash_start;
        if (age >= flash_ms) {
            flash_start = 0;
            return -1;
        }
        // Steps of 12 keep it to about a dozen compositions however fast the game presents.
        return (210 - int(age * 210 / flash_ms)) / 12 * 12;
    }

    static unsigned long long clock() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now().time_since_epoch())
            .count();
    }

    // The play journal's cards (kind 3, the launcher's journal_screen.hpp tells the same story): "Where you left off"
    // once a resumed game is up, from RGDS_RESUME_NOTE ("header<TAB>detail", only for a launch that lands on the
    // automatic checkpoint, runtime/emulators.py), and "Welcome back" after the device slept two minutes or more.
    // RGDS_GAME_TITLE names the game. Called from ready(), with the overlay locked.
    unsigned long long notes_started = 0, asleep_checked = 0;
    bool resume_noted = false;
    long long asleep_base = -1;

    static long long suspended_seconds() {
        // The boot clock runs on through a suspend and the monotonic one does not: their gap is time asleep.
#ifdef CLOCK_BOOTTIME
        timespec boot{}, mono{};
        if (clock_gettime(CLOCK_BOOTTIME, &boot) != 0 || clock_gettime(CLOCK_MONOTONIC, &mono) != 0) {
            return -1;
        }
        return (long long)boot.tv_sec - (long long)mono.tv_sec;
#else
        return -1;
#endif
    }

    static std::string away_span(long long seconds) {
        const long long hours = seconds / 3600, minutes = (seconds / 60) % 60, days = hours / 24;
        if (days >= 2) {
            return std::to_string(days) + "d";
        }
        if (hours) {
            return std::to_string(hours) + "h" + (minutes ? " " + std::to_string(minutes) + "m" : "");
        }
        return std::to_string(std::max(1LL, minutes)) + "m";
    }

    void journal_notes() {
        const auto now = clock();
        if (!notes_started) {
            notes_started = now;
        }
        const char* game = std::getenv("RGDS_GAME_TITLE");
        const std::string title = game ? game : "";
        if (!resume_noted && now - notes_started >= 1200) {
            resume_noted = true;
            const char* note = std::getenv("RGDS_RESUME_NOTE");
            if (note && *note && !title.empty()) {
                const std::string text = note;
                const auto tab = text.find('\t');
                if (toasts.size() >= 6) {
                    toasts.pop_front();
                }
                toasts.push_back(Toast{3, 0, title, tab == std::string::npos ? std::string() : text.substr(tab + 1),
                                       text.substr(0, tab), 4500, 0});
            }
        }
        if (now - asleep_checked < 1000) {
            return;
        }
        asleep_checked = now;
        const long long asleep = suspended_seconds();
        if (asleep < 0) {
            return;
        }
        if (asleep_base >= 0 && asleep - asleep_base >= 120 && !title.empty()) {
            std::string away = hud::word("RGDS_HUD_AWAY", "Away for {0}");
            const auto at = away.find("{0}");
            if (at != std::string::npos) {
                away.replace(at, 3, away_span(asleep - asleep_base));
            }
            if (toasts.size() >= 6) {
                toasts.pop_front();
            }
            // A moment after the wake, so the panels are lit before it starts.
            toasts.push_back(
                Toast{3, 0, title, away, hud::word("RGDS_HUD_WELCOME_BACK", "Welcome back"), 4000, now + 700});
        }
        asleep_base = asleep;
    }

    bool ready(bool visible) {
        journal_notes();
        const char* path = std::getenv("RGDS_OVERLAY_FILE");
        bool menu = visible && path && frame.open(path, false) && frame.refresh();
        bool hud = volume_level >= 0 && clock() < volume_until;
        bool fps = fps_value >= 0 && !menu;
        bool ff = ff_active && !menu;
        if (toast_on && clock() >= toast_until) {
            toast_on = false;
            note_showing = false;
        }
        if (!toast_on && !menu && !toasts.empty() && clock() >= toasts.front().not_before) {
            toast_now = std::move(toasts.front());
            toasts.pop_front();
            toast_on = true;
            toast_until = clock() + (toast_now.ms ? toast_now.ms : toast_now.kind == 0 ? 4000 : 2500);
            ++toast_serial;
        }
        bool toast = toast_on && !menu;
        const int level = menu ? -1 : flash_level();
        const bool flash = level > 0;
        if (!menu && !hud && !fps && !ff && !toast && !flash) {
            menu_visible = hud_visible = fps_visible = ff_visible = toast_visible = flash_visible = false;
            return false;
        }
        if (menu != menu_visible || hud != hud_visible || fps != fps_visible || ff != ff_visible ||
            toast != toast_visible || flash != flash_visible || (flash && drawn_flash != level) ||
            (toast && drawn_toast != toast_serial) || (fps && drawn_fps != fps_value) ||
            (menu && menu_version != frame.version()) || (hud && drawn_volume != volume_level)) {
            // A plain menu already has stable owned pixels. Only a HUD needs
            // composition, and a HUD alone has no bottom panel to copy/draw;
            // a notice is the bottom panel's.
            if (hud || fps || ff || toast || flash) {
                composite.resize(overlay_panel_bytes * (menu || toast || flash ? 2 : 1));
                RGDS_PROFILE(composites, 1);
                if (menu) {
                    std::memcpy(composite.data(), frame.panel(0), composite.size());
                } else {
                    std::fill(composite.begin(), composite.end(), flash ? (unsigned char)level : 0);
                }
                if (hud) {
                    draw_volume_hud(composite.data(), volume_level);
                }
                if (ff) {
                    draw_fast_forward_hud(composite.data());
                }
                if (fps) {
                    draw_fps_hud(composite.data(), fps_value, fps_game);
                }
                if (toast) {
                    hud::toast(composite.data() + overlay_panel_bytes, toast_now.kind, toast_now.title,
                               toast_now.detail, toast_now.points, toast_now.header);
                }
            }
            menu_visible = menu;
            hud_visible = hud;
            fps_visible = fps;
            ff_visible = ff;
            toast_visible = toast;
            flash_visible = flash;
            drawn_flash = level;
            drawn_toast = toast_serial;
            drawn_fps = fps_value;
            menu_version = frame.version();
            drawn_volume = volume_level;
            ++composite_version;
        }
        return true;
    }

    const unsigned char* pixels(int index) const {
        return (hud_visible || fps_visible || ff_visible || toast_visible || flash_visible)
                   ? composite.data() + index * overlay_panel_bytes
                   : frame.panel(index);
    }

    bool has_panel(int index) const {
        return menu_visible || flash_visible || ((hud_visible || fps_visible || ff_visible) && index == 0) ||
               (toast_visible && index == 1);
    }

    void acknowledge() {
        if (menu_visible) {
            frame.acknowledge();
        }
    }

    int panel(SDL_Window* window) {
        static auto display = overlay_sdl<decltype(&SDL_GetWindowDisplayIndex)>("SDL_GetWindowDisplayIndex");
        static auto title = overlay_sdl<decltype(&SDL_GetWindowTitle)>("SDL_GetWindowTitle");
        const char* name = window && title ? title(window) : nullptr;
        // DSCore's windows go by display: 0 is the top panel on Weston and on
        // KMSDRM, where RGDS swaps the windows' contents (--screen bottom).
        // Without that swap (RG DS OS) each window shows what its title says.
        if (name && std::strstr(name, "RG DS Core") && window && display) {
            return dscore_screens_swapped() ? (display(window) == 1 ? 1 : 0) : std::strstr(name, "Bottom") ? 1 : 0;
        }
        return (window && display && display(window) == 1) ||
                       (name && (std::strstr(name, "Bottom") || std::strstr(name, "bottom")))
                   ? 1
                   : 0;
    }

public:
    // Which panel a renderer's window is on: 0 the upper one, 1 the lower.
    int panel_of(SDL_Renderer* renderer) {
        static auto window = overlay_sdl<decltype(&SDL_RenderGetWindow)>("SDL_RenderGetWindow");
        return window ? panel(window(renderer)) : 0;
    }

    // The bridge's buzz for a screenshot's shutter; called with the overlay locked, from a present thread.
    void (*on_shutter)() = nullptr;

    // An engine's notice for the lower panel; at most a few wait their turn.
    void toast(int kind, std::string title, std::string detail, int points) {
        std::lock_guard<std::mutex> guard(mutex);
        if (toasts.size() >= 6) {
            toasts.pop_front();
        }
        toasts.push_back(Toast{kind, points, std::move(title), std::move(detail), {}, 0, 0});
    }

    // Leaving the game: a card on the lower panel ahead of any notice still waiting, up until the process goes, so
    // the seconds a big checkpoint takes to write (a Dreamcast's is ~37 MB) read as saving rather than a freeze.
    void busy(std::string header, std::string title, std::string detail) {
        std::lock_guard<std::mutex> guard(mutex);
        toasts.clear();
        toast_now = Toast{3, 0, std::move(title), std::move(detail), std::move(header), 0, 0};
        toast_on = true;
        note_showing = false;
        toast_until = ~0ull;
        ++toast_serial;
    }

    // A checkpoint button's note on the lower panel: at once, since it answers a press. Another notice on show
    // (an achievement) comes back after it.
    void note(std::string header, std::string title) {
        std::lock_guard<std::mutex> guard(mutex);
        if (toast_on && !note_showing) {
            toast_now.not_before = 0;
            toasts.push_front(std::move(toast_now));
        }
        toast_now = Toast{3, 0, std::move(title), {}, std::move(header), 0, 0};
        toast_on = true;
        note_showing = true;
        toast_until = clock() + 2000;
        ++toast_serial;
    }

    void fps(double value, bool game = false) {
        std::lock_guard<std::mutex> guard(mutex);
        if (fps_game != game) {
            drawn_fps = -1;
        }
        fps_value = value;
        fps_game = game;
    }

    void fast_forward(bool active) {
        std::lock_guard<std::mutex> guard(mutex);
        ff_active = active;
    }

    void volume(int level) {
        std::lock_guard<std::mutex> guard(mutex);
        volume_level = std::clamp(level, 0, 100);
        volume_until = clock() + 1800;
    }

    // The launcher's capture request (RGDS_CONTROL_FILE.capture, one token
    // per request), polled at most every 100 ms before composition. True when
    // this call (before or after the HUD, per the token) should capture.
    bool capture_wanted(bool after_hud) {
        if (after_hud && !capture_active) {
            return false;
        }
        const char* control = std::getenv("RGDS_CONTROL_FILE");
        if (!control) {
            return false;
        }
        static const std::string request = std::string(control) + ".capture";
        auto time = clock();
        if (!after_hud && (!capture_poll_at || time - capture_poll_at >= 100)) {
            capture_poll_at = time;
            RGDS_PROFILE(capture_checks, 1);
            std::ifstream input(request);
            std::string token;
            capture_active = bool(input >> token);
            if (capture_active && token != capture_token) {
                capture_token = token;
                captured[0] = captured[1] = false;
            }
        }
        return capture_active && (capture_token.rfind("hud-", 0) == 0) == after_hud;
    }

    // A finished panel capture: published atomically; the request is
    // acknowledged (removed) once both panels, or the combined frame, are out.
    void publish_capture(SDL_Surface* bitmap, int index, bool combined) {
        static auto file = overlay_sdl<decltype(&SDL_RWFromFile)>("SDL_RWFromFile");
        static auto save = overlay_sdl<decltype(&SDL_SaveBMP_RW)>("SDL_SaveBMP_RW");
        const char* control = std::getenv("RGDS_CONTROL_FILE");
        if (!control || !file || !save) {
            return;
        }
        std::string output = std::string(control) + (combined ? ".capture-combined.bmp"
                                                     : index  ? ".capture-bottom.bmp"
                                                              : ".capture-top.bmp");
        auto* stream = file((output + ".pending").c_str(), "wb");
        if (stream && save(bitmap, stream, 1) == 0) {
            rename((output + ".pending").c_str(), output.c_str());
            captured[index] = true;
            if (combined) {
                captured[1] = true;
            }
        }
        // A screenshot (not the menu's backdrop): the shutter shows on the first panel out, after its pixels are saved.
        if (captured[index] && capture_token.rfind("shot-", 0) == 0 && flashed_token != capture_token) {
            flashed_token = capture_token;
            flash_start = clock();
            if (on_shutter) {
                on_shutter();
            }
        }
        if (captured[0] && captured[1]) {
            unlink((std::string(control) + ".capture").c_str());
            capture_active = false;
        }
    }

    // Ordinary captures omit UI for save thumbnails. A diagnostic hud- token
    // captures after composition, allowing on-device verification of owned HUDs.
    void capture(SDL_Renderer* renderer, bool after_hud = false) {
        std::lock_guard<std::mutex> guard(mutex);
        if (!capture_wanted(after_hud)) {
            return;
        }
        static auto size = overlay_sdl<decltype(&SDL_GetRendererOutputSize)>("SDL_GetRendererOutputSize");
        static auto create = overlay_sdl<decltype(&SDL_CreateRGBSurfaceWithFormat)>("SDL_CreateRGBSurfaceWithFormat");
        static auto read = overlay_sdl<decltype(&SDL_RenderReadPixels)>("SDL_RenderReadPixels");
        static auto release = overlay_sdl<decltype(&SDL_FreeSurface)>("SDL_FreeSurface");
        if (!size || !create || !read || !release) {
            return;
        }
        int w = 0, h = 0;
        if (size(renderer, &w, &h) != 0 || w <= 0 || h <= 0 || w * h > 4096 * 4096) {
            return;
        }
        using Window = SDL_Window* (*)(SDL_Renderer*);
        static auto window = overlay_sdl<Window>("SDL_RenderGetWindow");
        bool combined = w >= h * 2 || h >= w * 3 / 2;
        int index = combined ? 0 : panel(window ? window(renderer) : nullptr);
        if (captured[index]) {
            return;
        }
        auto* bitmap = create(0, w, h, 32, SDL_PIXELFORMAT_RGBA32);
        if (!bitmap) {
            return;
        }
        if (read(renderer, nullptr, bitmap->format->format, bitmap->pixels, bitmap->pitch) == 0) {
            publish_capture(bitmap, index, combined);
        }
        release(bitmap);
    }

    // The same capture from DSCore's direct present (rgds_present_canvas):
    // the frame as 0xAARRGGBB words, `pitch` words apart, panel `index`.
    void capture_canvas(const uint32_t* px, int w, int h, int pitch, int index, bool after_hud) {
        std::lock_guard<std::mutex> guard(mutex);
        if (!capture_wanted(after_hud) || w <= 0 || h <= 0 || w * h > 4096 * 4096) {
            return;
        }
        bool combined = w >= h * 2 || h >= w * 3 / 2;
        if (combined) {
            index = 0;
        }
        if (captured[index]) {
            return;
        }
        static auto create = overlay_sdl<decltype(&SDL_CreateRGBSurfaceWithFormat)>("SDL_CreateRGBSurfaceWithFormat");
        static auto release = overlay_sdl<decltype(&SDL_FreeSurface)>("SDL_FreeSurface");
        if (!create || !release) {
            return;
        }
        auto* bitmap = create(0, w, h, 32, SDL_PIXELFORMAT_RGBA32);
        if (!bitmap) {
            return;
        }
        for (int y = 0; y < h; y++) {
            auto* out = static_cast<unsigned char*>(bitmap->pixels) + size_t(y) * bitmap->pitch;
            const uint32_t* in = px + size_t(y) * pitch;
            for (int x = 0; x < w; x++) {
                const uint32_t v = in[x];
                out[x * 4] = (v >> 16) & 255;
                out[x * 4 + 1] = (v >> 8) & 255;
                out[x * 4 + 2] = v & 255;
                out[x * 4 + 3] = 255;
            }
        }
        publish_capture(bitmap, index, combined);
        release(bitmap);
    }

    void capture_gl(SDL_Window* window) {
        std::lock_guard<std::mutex> guard(mutex);
        const char* control = std::getenv("RGDS_CONTROL_FILE");
        if (!control) {
            return;
        }
        auto time = clock();
        if (!capture_poll_at || time - capture_poll_at >= 100) {
            capture_poll_at = time;
            std::ifstream input(std::string(control) + ".capture");
            std::string token;
            capture_active = bool(input >> token);
            if (capture_active && token != capture_token) {
                capture_token = token;
                captured[0] = captured[1] = false;
            }
        }
        if (!capture_active) {
            return;
        }
        static auto proc = overlay_sdl<decltype(&SDL_GL_GetProcAddress)>("SDL_GL_GetProcAddress");
        static auto size = overlay_sdl<decltype(&SDL_GL_GetDrawableSize)>("SDL_GL_GetDrawableSize");
        static auto create = overlay_sdl<decltype(&SDL_CreateRGBSurfaceWithFormat)>("SDL_CreateRGBSurfaceWithFormat");
        static auto release = overlay_sdl<decltype(&SDL_FreeSurface)>("SDL_FreeSurface");
        if (!proc || !size || !create || !release) {
            return;
        }
        using Read = void (*)(int, int, int, int, unsigned, unsigned, void*);
        using Get = void (*)(unsigned, int*);
        using Set = void (*)(unsigned, int);
        auto read = reinterpret_cast<Read>(proc("glReadPixels"));
        auto get = reinterpret_cast<Get>(proc("glGetIntegerv"));
        auto set = reinterpret_cast<Set>(proc("glPixelStorei"));
        if (!read || !get || !set) {
            return;
        }
        int w = 0, h = 0;
        size(window, &w, &h);
        if (w <= 0 || h <= 0 || w > 2560 || h > 1920) {
            return;
        }
        bool combined = w >= h * 2 || h >= w * 3 / 2;
        int index = combined ? 0 : panel(window);
        if (captured[index]) {
            return;
        }
        auto* bitmap = create(0, w, h, 32, SDL_PIXELFORMAT_RGBA32);
        if (!bitmap) {
            return;
        }
        int alignment = 4;
        get(0x0d05, &alignment);
        set(0x0d05, 4);
        read(0, 0, w, h, 0x1908, 0x1401, bitmap->pixels);
        set(0x0d05, alignment);
        auto* bytes = static_cast<unsigned char*>(bitmap->pixels);
        for (int y = 0; y < h / 2; y++) {
            for (int x = 0; x < bitmap->pitch; x++) {
                std::swap(bytes[y * bitmap->pitch + x], bytes[(h - 1 - y) * bitmap->pitch + x]);
            }
        }
        publish_capture(bitmap, index, combined);
        release(bitmap);
    }

    // The overlay over DSCore's direct present: the finished frame of panel
    // `index` as 0xAARRGGBB words (`pitch` words apart) before it is copied to
    // the scanout buffer. The same composition as renderer()/gl(): a live
    // menu darkens the held game first, then the panel's premultiplied RGBA
    // pixels go over it (nearest-sampled when the frame is not 640x480).
    void canvas(uint32_t* px, int w, int h, int pitch, int index, bool visible) {
        std::lock_guard<std::mutex> guard(mutex);
        if (w <= 0 || h <= 0 || !ready(visible) || !has_panel(index)) {
            return;
        }
        static const bool live_menu = [] {
            const char* v = std::getenv("RGDS_MENU_LIVE");
            return v && std::string(v) == "1";
        }();
        if (live_menu && menu_visible) {
            // SDL's fill of (0,0,0,150) over the frame: 105/255 of each channel.
            for (int y = 0; y < h; y++) {
                uint32_t* row = px + size_t(y) * pitch;
                for (int x = 0; x < w; x++) {
                    const uint32_t v = row[x];
                    row[x] = 0xFF000000u | ((((v & 0xFF00FFu) * 105u) >> 8) & 0xFF00FFu) |
                             ((((v & 0xFF00u) * 105u) >> 8) & 0xFF00u);
                }
            }
        }
        const unsigned char* source = pixels(index);
        const Box& b = box(index);
        // The frame's rows/columns the box maps onto (whole frame when it is not 640x480).
        const int y_lo = h == 480 ? b.y0 : 0, y_hi = h == 480 ? b.y1 : h, x_lo = w == 640 ? b.x0 : 0,
                  x_hi = w == 640 ? b.x1 : w;
        for (int y = y_lo; y < y_hi; y++) {
            const unsigned char* in = source + size_t(h == 480 ? y : y * 480 / h) * 640 * 4;
            uint32_t* row = px + size_t(y) * pitch;
            for (int x = x_lo; x < x_hi; x++) {
                const unsigned char* s = in + (w == 640 ? x : x * 640 / w) * 4;
                const unsigned a = s[3];
                if (!a) {
                    continue;
                }
                if (a == 255) {
                    row[x] = 0xFF000000u | (unsigned(s[0]) << 16) | (unsigned(s[1]) << 8) | s[2];
                    continue;
                }
                const uint32_t v = row[x];
                const unsigned inverse = 255 - a;
                const unsigned r = s[0] + (((v >> 16) & 255) * inverse + 127) / 255,
                               g = s[1] + (((v >> 8) & 255) * inverse + 127) / 255,
                               b = s[2] + ((v & 255) * inverse + 127) / 255;
                row[x] = 0xFF000000u | (std::min(r, 255u) << 16) | (std::min(g, 255u) << 8) | std::min(b, 255u);
            }
        }
        RGDS_PROFILE(draws, 1);
        acknowledge();
    }

    void renderer(SDL_Renderer* renderer, bool visible) {
        std::lock_guard<std::mutex> guard(mutex);
        if (!ready(visible)) {
            return;
        }
#define FN(name) static auto name = overlay_sdl<decltype(&SDL_##name)>("SDL_" #name)
        FN(GetRendererOutputSize);
        FN(RenderGetLogicalSize);
        FN(RenderGetScale);
        FN(RenderGetViewport);
        FN(RenderGetClipRect);
        FN(RenderIsClipEnabled);
        FN(RenderSetLogicalSize);
        FN(RenderSetScale);
        FN(RenderSetViewport);
        FN(RenderSetClipRect);
        FN(GetRenderTarget);
        FN(SetRenderTarget);
        FN(RenderGetIntegerScale);
        FN(RenderSetIntegerScale);
        FN(CreateTexture);
        FN(UpdateTexture);
        FN(SetTextureBlendMode);
        FN(ComposeCustomBlendMode);
        FN(RenderCopy);
#undef FN
        if (!GetRendererOutputSize || !RenderGetLogicalSize || !RenderGetScale || !RenderGetViewport ||
            !RenderGetClipRect || !RenderIsClipEnabled || !RenderSetLogicalSize || !RenderSetScale ||
            !RenderSetViewport || !RenderSetClipRect || !GetRenderTarget || !SetRenderTarget || !CreateTexture ||
            !UpdateTexture || !SetTextureBlendMode || !ComposeCustomBlendMode || !RenderCopy) {
            return;
        }
        int w = 0, h = 0, lw = 0, lh = 0;
        float sx = 1, sy = 1;
        SDL_Rect viewport{}, clip{};
        if (GetRendererOutputSize(renderer, &w, &h) != 0 || w <= 0 || h <= 0) {
            return;
        }
        using Window = SDL_Window* (*)(SDL_Renderer*);
        static auto window = overlay_sdl<Window>("SDL_RenderGetWindow");
        auto* output_window = window ? window(renderer) : nullptr;
        auto* target = GetRenderTarget(renderer);
        int single = !target && w < h * 2 && h < w * 3 / 2 ? panel(output_window) : -1;
        auto required = [&](int index) {
            return has_panel(index) && (single < 0 || single == index);
        };
        if (!required(0) && !required(1)) {
            return;
        }
        RenderGetLogicalSize(renderer, &lw, &lh);
        RenderGetScale(renderer, &sx, &sy);
        RenderGetViewport(renderer, &viewport);
        RenderGetClipRect(renderer, &clip);
        bool clipped = RenderIsClipEnabled(renderer);
        bool integer = RenderGetIntegerScale && RenderGetIntegerScale(renderer);
        auto& cached = textures[renderer];
        static auto blend =
            ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD,
                                   SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
        for (int i = 0; i < 2; i++) {
            if (required(i)) {
                if (!cached.texture[i]) {
                    cached.texture[i] =
                        CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, 640, 480);
                    if (cached.texture[i] && SetTextureBlendMode(cached.texture[i], blend) != 0) {
                        cached.straight[i] = true;
                        SetTextureBlendMode(cached.texture[i], SDL_BLENDMODE_BLEND);
                    }
                }
                if (!cached.texture[i]) {
                    return;
                }
                if (cached.version[i] != composite_version) {
                    const unsigned char* data = pixels(i);
                    if (cached.straight[i]) {
                        auto& straight = cached.conversion;
                        straight.assign(data, data + overlay_panel_bytes);
                        for (size_t n = 0; n < straight.size(); n += 4) {
                            unsigned alpha = straight[n + 3];
                            if (alpha == 255) {
                                continue;
                            }
                            if (!alpha) {
                                straight[n] = straight[n + 1] = straight[n + 2] = 0;
                                continue;
                            }
                            for (int c = 0; c < 3; c++) {
                                straight[n + c] = std::min(255u, unsigned(straight[n + c]) * 255 / alpha);
                            }
                        }
                        data = straight.data();
                    }
                    RGDS_PROFILE(texture_uploads, 1);
                    if (UpdateTexture(cached.texture[i], nullptr, data, 640 * 4) != 0) {
                        return;
                    }
                    cached.version[i] = composite_version;
                }
            }
        }
        if (SetRenderTarget(renderer, nullptr) != 0) {
            return;
        }
        if (GetRendererOutputSize(renderer, &w, &h) != 0 || w <= 0 || h <= 0) {
            SetRenderTarget(renderer, target);
            return;
        }
        if (RenderSetIntegerScale) {
            RenderSetIntegerScale(renderer, SDL_FALSE);
        }
        RenderSetLogicalSize(renderer, 0, 0);
        RenderSetScale(renderer, 1, 1);
        RenderSetViewport(renderer, nullptr);
        RenderSetClipRect(renderer, nullptr);
        bool ok = true;
        // A live menu (DSCore on direct display) lies over the held game frame:
        // darken that frame so the menu reads clearly. Captures were taken before this.
        static const bool live_menu = [] {
            const char* v = std::getenv("RGDS_MENU_LIVE");
            return v && std::string(v) == "1";
        }();
        if (live_menu && menu_visible) {
            static auto GetRenderDrawColor = overlay_sdl<decltype(&SDL_GetRenderDrawColor)>("SDL_GetRenderDrawColor");
            static auto SetRenderDrawColor = overlay_sdl<decltype(&SDL_SetRenderDrawColor)>("SDL_SetRenderDrawColor");
            static auto GetRenderDrawBlendMode =
                overlay_sdl<decltype(&SDL_GetRenderDrawBlendMode)>("SDL_GetRenderDrawBlendMode");
            static auto SetRenderDrawBlendMode =
                overlay_sdl<decltype(&SDL_SetRenderDrawBlendMode)>("SDL_SetRenderDrawBlendMode");
            static auto RenderFillRect = overlay_sdl<decltype(&SDL_RenderFillRect)>("SDL_RenderFillRect");
            Uint8 r = 0, g = 0, b = 0, a = 0;
            SDL_BlendMode mode = SDL_BLENDMODE_NONE;
            if (GetRenderDrawColor && SetRenderDrawColor && GetRenderDrawBlendMode && SetRenderDrawBlendMode &&
                RenderFillRect && GetRenderDrawColor(renderer, &r, &g, &b, &a) == 0 &&
                GetRenderDrawBlendMode(renderer, &mode) == 0) {
                SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
                SetRenderDrawColor(renderer, 0, 0, 0, 150);
                RenderFillRect(renderer, nullptr);
                SetRenderDrawColor(renderer, r, g, b, a);
                SetRenderDrawBlendMode(renderer, mode);
            }
        }
        if (w >= h * 2) {
            for (int i = 0; i < 2; i++) {
                if (has_panel(i)) {
                    SDL_Rect box{i * w / 2, 0, w / 2, h};
                    RGDS_PROFILE(draws, 1);
                    ok = RenderCopy(renderer, cached.texture[i], nullptr, &box) == 0 && ok;
                }
            }
        } else if (h >= w * 3 / 2) {
            for (int i = 0; i < 2; i++) {
                if (has_panel(i)) {
                    SDL_Rect box{0, i * h / 2, w, h / 2};
                    RGDS_PROFILE(draws, 1);
                    ok = RenderCopy(renderer, cached.texture[i], nullptr, &box) == 0 && ok;
                }
            }
        } else {
            int index = panel(output_window);
            if (has_panel(index)) {
                SDL_Rect box{0, 0, w, h};
                RGDS_PROFILE(draws, 1);
                ok = RenderCopy(renderer, cached.texture[index], nullptr, &box) == 0;
            }
        }
        SetRenderTarget(renderer, target);
        if (RenderSetIntegerScale) {
            RenderSetIntegerScale(renderer, integer ? SDL_TRUE : SDL_FALSE);
        }
        RenderSetLogicalSize(renderer, lw, lh);
        RenderSetScale(renderer, sx, sy);
        RenderSetViewport(renderer, &viewport);
        RenderSetClipRect(renderer, clipped ? &clip : nullptr);
        if (ok) {
            acknowledge();
        }
    }

    void destroy(SDL_Renderer* renderer) {
        std::lock_guard<std::mutex> guard(mutex);
        auto found = textures.find(renderer);
        if (found == textures.end()) {
            return;
        }
        static auto release = overlay_sdl<decltype(&SDL_DestroyTexture)>("SDL_DestroyTexture");
        if (release) {
            for (auto texture : found->second.texture) {
                if (texture) {
                    release(texture);
                }
            }
        }
        textures.erase(found);
    }

    void destroy_gl(SDL_GLContext context) {
        std::lock_guard<std::mutex> guard(mutex);
        contexts.erase(context);
    }

    void gl(SDL_Window* window, bool visible) {
        std::lock_guard<std::mutex> guard(mutex);
        if (!ready(visible)) {
            return;
        }
        using U = unsigned int;
        using I = int;
        using B = unsigned char;
        using P = std::ptrdiff_t;
        static auto proc = overlay_sdl<decltype(&SDL_GL_GetProcAddress)>("SDL_GL_GetProcAddress");
        static auto context = overlay_sdl<decltype(&SDL_GL_GetCurrentContext)>("SDL_GL_GetCurrentContext");
        static auto drawable = overlay_sdl<decltype(&SDL_GL_GetDrawableSize)>("SDL_GL_GetDrawableSize");
        if (!proc || !context || !drawable) {
            return;
        }
        int w = 0, h = 0;
        drawable(window, &w, &h);
        if (w <= 0 || h <= 0) {
            return;
        }
        bool combined = w >= h * 2 || h >= w * 3 / 2;
        int single = combined ? -1 : panel(window);
        auto required = [&](int index) {
            return has_panel(index) && (single < 0 || single == index);
        };
        if (!required(0) && !required(1)) {
            return;
        }
        void* current = context();
        if (!current) {
            return;
        }
        auto& gpu = contexts[current];
        size_t function = 0;
#define GL(name, ret, args)                                                                                            \
    auto& entry_##name = gpu.functions[function++];                                                                    \
    if (!entry_##name) {                                                                                               \
        RGDS_PROFILE(gl_lookups, 1);                                                                                   \
        entry_##name = proc("gl" #name);                                                                               \
    }                                                                                                                  \
    auto name = reinterpret_cast<ret(*) args>(entry_##name);                                                           \
    if (!name)                                                                                                         \
    return
        GL(GetIntegerv, void, (U, I*));
        GL(GetBooleanv, void, (U, B*));
        GL(IsEnabled, B, (U));
        GL(Enable, void, (U));
        GL(Disable, void, (U));
        GL(CreateShader, U, (U));
        GL(ShaderSource, void, (U, I, const char* const*, const I*));
        GL(CompileShader, void, (U));
        GL(GetShaderiv, void, (U, U, I*));
        GL(DeleteShader, void, (U));
        GL(CreateProgram, U, ());
        GL(AttachShader, void, (U, U));
        GL(BindAttribLocation, void, (U, U, const char*));
        GL(LinkProgram, void, (U));
        GL(GetProgramiv, void, (U, U, I*));
        GL(UseProgram, void, (U));
        GL(GetUniformLocation, I, (U, const char*));
        GL(Uniform1i, void, (I, I));
        GL(GenTextures, void, (I, U*));
        GL(BindTexture, void, (U, U));
        GL(TexParameteri, void, (U, U, I));
        GL(TexImage2D, void, (U, I, I, I, I, I, U, U, const void*));
        GL(ActiveTexture, void, (U));
        GL(PixelStorei, void, (U, I));
        GL(TexSubImage2D, void, (U, I, I, I, I, I, U, U, const void*));
        GL(GenBuffers, void, (I, U*));
        GL(BindBuffer, void, (U, U));
        GL(BufferData, void, (U, P, const void*, U));
        GL(GetVertexAttribiv, void, (U, U, I*));
        GL(GetVertexAttribPointerv, void, (U, U, void**));
        GL(VertexAttribPointer, void, (U, I, U, B, I, const void*));
        GL(EnableVertexAttribArray, void, (U));
        GL(DisableVertexAttribArray, void, (U));
        GL(BlendFuncSeparate, void, (U, U, U, U));
        GL(BlendEquationSeparate, void, (U, U));
        GL(ColorMask, void, (B, B, B, B));
        GL(Viewport, void, (I, I, I, I));
        GL(BindFramebuffer, void, (U, U));
        GL(DrawArrays, void, (U, I, I));
#undef GL
        if (!gpu.program) {
            const char* vertex =
                "attribute vec2 position;attribute vec2 uv;varying vec2 texcoord;void main(){texcoord=uv;gl_Position=vec4(position,0.0,1.0);}";
            const char* fragment =
                "precision mediump float;varying vec2 texcoord;uniform sampler2D image;void main(){gl_FragColor=texture2D(image,texcoord);}";
            auto compile = [&](U type, const char* source) {
                U shader = CreateShader(type);
                ShaderSource(shader, 1, &source, nullptr);
                CompileShader(shader);
                I ok = 0;
                GetShaderiv(shader, 0x8b81, &ok);
                if (!ok) {
                    DeleteShader(shader);
                    return U(0);
                }
                return shader;
            };
            U vs = compile(0x8b31, vertex), fs = compile(0x8b30, fragment);
            if (!vs || !fs) {
                if (vs) {
                    DeleteShader(vs);
                }
                if (fs) {
                    DeleteShader(fs);
                }
                return;
            }
            gpu.program = CreateProgram();
            AttachShader(gpu.program, vs);
            AttachShader(gpu.program, fs);
            BindAttribLocation(gpu.program, 0, "position");
            BindAttribLocation(gpu.program, 1, "uv");
            LinkProgram(gpu.program);
            DeleteShader(vs);
            DeleteShader(fs);
            I linked = 0;
            GetProgramiv(gpu.program, 0x8b82, &linked);
            if (!linked) {
                gpu.program = 0;
                return;
            }
            GenTextures(2, gpu.texture);
            GenBuffers(1, &gpu.buffer);
            gpu.image = GetUniformLocation(gpu.program, "image");
        }
        I old_program = 0, old_active = 0, old_texture = 0, old_buffer = 0, old_framebuffer = 0, old_unpack = 0,
          viewport[4]{}, src_rgb = 0, dst_rgb = 0, src_alpha = 0, dst_alpha = 0, eq_rgb = 0, eq_alpha = 0;
        B mask[4]{};
        GetIntegerv(0x8b8d, &old_program);
        GetIntegerv(0x84e0, &old_active);
        ActiveTexture(0x84c0);
        GetIntegerv(0x8069, &old_texture);
        GetIntegerv(0x8894, &old_buffer);
        GetIntegerv(0x8ca6, &old_framebuffer);
        GetIntegerv(0x0cf5, &old_unpack);
        GetIntegerv(0x0ba2, viewport);
        GetBooleanv(0x0c23, mask);
        GetIntegerv(0x80c9, &src_rgb);
        GetIntegerv(0x80c8, &dst_rgb);
        GetIntegerv(0x80cb, &src_alpha);
        GetIntegerv(0x80ca, &dst_alpha);
        GetIntegerv(0x8009, &eq_rgb);
        GetIntegerv(0x883d, &eq_alpha);
        const U modes[5] = {0x0be2, 0x0c11, 0x0b71, 0x0b90, 0x0b44};
        B enabled[5]{};
        for (int i = 0; i < 5; i++) {
            enabled[i] = IsEnabled(modes[i]);
        }

        struct Attribute {
            I size, type, normalized, stride, buffer, enabled;
            void* pointer;
        };

        Attribute attributes[2]{};
        for (U i = 0; i < 2; i++) {
            auto& a = attributes[i];
            GetVertexAttribiv(i, 0x8623, &a.size);
            GetVertexAttribiv(i, 0x8625, &a.type);
            GetVertexAttribiv(i, 0x886a, &a.normalized);
            GetVertexAttribiv(i, 0x8624, &a.stride);
            GetVertexAttribiv(i, 0x889f, &a.buffer);
            GetVertexAttribiv(i, 0x8622, &a.enabled);
            GetVertexAttribPointerv(i, 0x8645, &a.pointer);
        }
        BindFramebuffer(0x8d40, 0);
        UseProgram(gpu.program);
        Uniform1i(gpu.image, 0);
        Enable(0x0be2);
        for (int i = 1; i < 5; i++) {
            Disable(modes[i]);
        }
        ColorMask(1, 1, 1, 1);
        BlendEquationSeparate(0x8006, 0x8006);
        BlendFuncSeparate(1, 0x0303, 1, 0x0303);
        PixelStorei(0x0cf5, 1);
        const float vertices[] = {-1, -1, 0, 1, 1, -1, 1, 1, -1, 1, 0, 0, 1, 1, 1, 0};
        BindBuffer(0x8892, gpu.buffer);
        if (!gpu.vertices) {
            BufferData(0x8892, sizeof(vertices), vertices, 0x88e4);
            gpu.vertices = true;
        }
        VertexAttribPointer(0, 2, 0x1406, 0, 4 * sizeof(float), nullptr);
        VertexAttribPointer(1, 2, 0x1406, 0, 4 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));
        EnableVertexAttribArray(0);
        EnableVertexAttribArray(1);
        for (int i = 0; i < 2; i++) {
            if (required(i) && gpu.version[i] != composite_version) {
                BindTexture(0x0de1, gpu.texture[i]);
                if (!gpu.version[i]) {
                    TexParameteri(0x0de1, 0x2801, 0x2601);
                    TexParameteri(0x0de1, 0x2800, 0x2601);
                    TexParameteri(0x0de1, 0x2802, 0x812f);
                    TexParameteri(0x0de1, 0x2803, 0x812f);
                    TexImage2D(0x0de1, 0, 0x1908, 640, 480, 0, 0x1908, 0x1401, pixels(i));
                } else {
                    TexSubImage2D(0x0de1, 0, 0, 0, 640, 480, 0x1908, 0x1401, pixels(i));
                }
                RGDS_PROFILE(texture_uploads, 1);
                gpu.version[i] = composite_version;
            }
        }
        if (w >= h * 2) {
            for (int i = 0; i < 2; i++) {
                if (has_panel(i)) {
                    Viewport(i * w / 2, 0, w / 2, h);
                    BindTexture(0x0de1, gpu.texture[i]);
                    DrawArrays(5, 0, 4);
                    RGDS_PROFILE(draws, 1);
                }
            }
        } else if (h >= w * 3 / 2) {
            for (int i = 0; i < 2; i++) {
                if (has_panel(i)) {
                    Viewport(0, (1 - i) * h / 2, w, h / 2);
                    BindTexture(0x0de1, gpu.texture[i]);
                    DrawArrays(5, 0, 4);
                    RGDS_PROFILE(draws, 1);
                }
            }
        } else {
            int index = panel(window);
            if (has_panel(index)) {
                Viewport(0, 0, w, h);
                BindTexture(0x0de1, gpu.texture[index]);
                DrawArrays(5, 0, 4);
                RGDS_PROFILE(draws, 1);
            }
        }
        for (U i = 0; i < 2; i++) {
            auto& a = attributes[i];
            BindBuffer(0x8892, a.buffer);
            VertexAttribPointer(i, a.size, a.type, a.normalized, a.stride, a.pointer);
            if (a.enabled) {
                EnableVertexAttribArray(i);
            } else {
                DisableVertexAttribArray(i);
            }
        }
        BindBuffer(0x8892, old_buffer);
        BindTexture(0x0de1, old_texture);
        ActiveTexture(old_active);
        PixelStorei(0x0cf5, old_unpack);
        UseProgram(old_program);
        BindFramebuffer(0x8d40, old_framebuffer);
        Viewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        ColorMask(mask[0], mask[1], mask[2], mask[3]);
        BlendFuncSeparate(src_rgb, dst_rgb, src_alpha, dst_alpha);
        BlendEquationSeparate(eq_rgb, eq_alpha);
        for (int i = 0; i < 5; i++) {
            if (enabled[i]) {
                Enable(modes[i]);
            } else {
                Disable(modes[i]);
            }
        }
        acknowledge();
    }
};
}
