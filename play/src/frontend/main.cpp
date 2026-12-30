// SPDX-License-Identifier: GPL-3.0-or-later
// rgds-play: the game on one panel, its companion on the other.
//
//   rgds-play --rom GAME --data DIR [--profiles DIR]... [--fonts DIR]
//             [--save-source DIR]... [--fit sharp|integer|smooth|4:3] [--second companion|off|swap|info|keyboard]
//             [--frame NAME] [--frames DIR] [--palette NAME] [--colour NAME] [--art DIR] [--frameskip N]
//
// --fit sharp (the default) fills the panel's width: the game is scaled up by
// a whole number on the GPU without smoothing, then down to the panel with
// it, so pixels stay crisp and the same size. integer keeps whole multiples
// (smaller, pixel exact); smooth fills with plain smoothing.
// --second: the companion on the second screen (default), nothing there
// (off), the companion on top and the game below (swap), or the quiet info
// screen with its own controls (info: companion/dock.hpp). The lower panel
// is a touch screen: the companion and the dock take its touches.
// --preferences: userdata/preferences.ini, the launcher's Theme & display
// (and ui.ini, system.ini beside it), which the second screen follows.
// --frame: something drawn around the game (ui/frame.hpp), which then places
// it: a built-in style of the game's own system (ui/frame_styles.hpp: dmg
// and the Pockets for gb, the gbc-* colours, indigo ... bar for gba) or the
// name of a picture frame, NAME.png in --frames
// (userdata/frames/<system>). off, another system's style, or a picture that
// cannot be read, leaves the fit to choose.
// --palette: the handheld an original Game Boy game is shown on (dmg, pocket,
// light, color, greys); --colour: how a Game Boy Color game's screen shows its
// colours (gbc, gbc-dim, vivid). See ui/colour.hpp.
// --frameskip: the game menu's Frameskip (Emulator) for a PSP game: 0 draws every frame, 1-3 may leave up to that
// many undrawn when the game falls behind. Left out, PPSSPP keeps the player's own choice (1, automatic).
// A self-paced core (the PSP) is held to the game's own frame rate by the clock as well as by the panel's refresh;
// RGDS_PLAY_FRAME_LIMIT=0 lets it run unlimited, as before.
//
// Under RG DS Core (RGDS_CORE set, the bridge preloaded) the shared in-game
// menu owns Home and the pad stays shared: F5 saves the machine to
// RGDS_STATE_SLOT, F7 loads it, Tab toggles fast-forward, and the bridge
// changes the view live through rgds_play_set_graphics. Run on its own (a
// desktop, tools/play_device.py) it grabs the RG DS pad, and Home, or
// Select+Start held for a second, saves and quits.
//
// RetroAchievements (app/achievements.hpp), when the launcher has it on and is signed in: --achievements ACCOUNT
// (runtime/achievements.py's account file), --achievements-helper SCRIPT (achievements.py, run with python3 as the
// player's way to the site), --achievements-badges DIR, --achievements-list FILE (what Game info shows). Unlocks and
// the rest pop up on the lower screen (frontend/achievement_toast.hpp).
//
// For tests (tools/play_drive.py replays a race through the real player):
// RGDS_PLAY_INPUT names a file of "FRAME BUTTONS" lines (A+LEFT, - for none)
// that replaces the pad from that frame on, RGDS_PLAY_SHOTS a folder that gets
// FRAME.bmp of both panels as presented every RGDS_PLAY_SHOT_EVERY frames
// (600), and RGDS_PLAY_QUIT_AT a frame to save and quit at.
#include "app/session.hpp"
#include "app/storage.hpp"
#include "platform/touch.hpp"
#include "ui/gb_palettes.hpp"
#include "frontend/achievement_toast.hpp"
#include "frontend/evdev_pad.hpp"
#include "frontend/stick_buttons.hpp"
#include "frontend/time_stretch.hpp"
#include "frontend/touch_marks.hpp"
#include "ui/colour.hpp"
#include "ui/frame.hpp"
#include "ui/screens.hpp"

#include <SDL2/SDL.h>
#ifdef __linux__
// The xdg_toplevel pointer in SDL's window info needs no Wayland headers.
#ifndef SDL_VIDEO_DRIVER_WAYLAND
#define SDL_VIDEO_DRIVER_WAYLAND 1
#endif
#include <SDL2/SDL_syswm.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <sched.h>
#endif
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <sstream>
#include <optional>
#include <string>
#include <vector>

using namespace play;

namespace {

// The session runner stops engines with SIGTERM: leave the loop and write the
// save like any other exit.
std::atomic<bool> stop_requested{false};

void request_stop(int) {
    stop_requested = true;
}

// The frame the game was left on, as last-frame.bmp beside its automatic checkpoint (RGDS_AUTOSTATE_FILE): the
// launcher's "Where you left off" card shows it as the game starts again. A 24-bit BMP of the core's own picture,
// written aside and renamed. Engines that draw through GL hand no picture; runtime/emulators.py falls back then.
void keep_last_frame(const Picture& game) {
    const char* state = std::getenv("RGDS_AUTOSTATE_FILE");
    if (!state || !*state || !game.px || game.w <= 0 || game.h <= 0 || game.w > 4096 || game.h > 4096) {
        return;
    }
    // An all-black picture is no frame at all (a GPU core that could not be read back): the launcher then uses the
    // menu's capture or the checkpoint's own picture instead of a black card.
    bool lit = false;
    for (int y = 0; y < game.h && !lit; y += 4) {
        for (int x = 0; x < game.w; x += 4) {
            if (game.at(x, y) & 0x00ffffffu) {
                lit = true;
                break;
            }
        }
    }
    if (!lit) {
        return;
    }
    const std::filesystem::path target = std::filesystem::path(state).parent_path() / "last-frame.bmp";
    const int row = (game.w * 3 + 3) & ~3;
    std::vector<uint8_t> file(54 + size_t(row) * size_t(game.h), 0);
    auto put32 = [&](size_t at, uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            file[at + i] = uint8_t(v >> (8 * i));
        }
    };
    file[0] = 'B';
    file[1] = 'M';
    put32(2, uint32_t(file.size()));
    put32(10, 54);
    put32(14, 40);
    put32(18, uint32_t(game.w));
    put32(22, uint32_t(game.h));
    file[26] = 1;
    file[28] = 24;
    put32(34, uint32_t(row * game.h));
    for (int y = 0; y < game.h; ++y) {
        uint8_t* out = &file[54 + size_t(game.h - 1 - y) * size_t(row)];
        for (int x = 0; x < game.w; ++x) {
            const uint32_t v = game.at(x, y); // 0xAABBGGRR
            out[x * 3] = uint8_t(v >> 16);
            out[x * 3 + 1] = uint8_t(v >> 8);
            out[x * 3 + 2] = uint8_t(v);
        }
    }
    const std::string pending = target.string() + ".pending";
    FILE* f = std::fopen(pending.c_str(), "wb");
    if (!f) {
        return;
    }
    const bool written = std::fwrite(file.data(), 1, file.size(), f) == file.size();
    if (std::fclose(f) == 0 && written) {
        std::rename(pending.c_str(), target.c_str());
    } else {
        std::remove(pending.c_str());
    }
}

enum FitMode {
    FitSharp = 0,
    FitInteger = 1,
    FitSmooth = 2,
    FitFourThree = 3
};

enum SecondMode {
    SecondCompanion = 0,
    SecondOff = 1,
    SecondSwap = 2,
    SecondInfo = 3,
    SecondKeyboard = 4
};

// Asked for by the bridge from its event hook (the main thread, between
// frames); taken up at the top of the next loop.
std::atomic<int> wanted_fit{-1}, wanted_second{-1};
std::atomic<int> wanted_colours{-1}; // palette * 16 + correction, set together
std::mutex wanted_frame_lock;
std::string wanted_frame; // empty: no change asked for
// Parked behind Home (rgds_play_park): 1 asked to park, 0 to come back; park_state is where the loop is.
std::atomic<int> wanted_park{-1}, park_state{0};
std::string wanted_park_log; // under wanted_frame_lock: where the log goes on coming back (a FIFO), empty: unchanged
// The game, for the bridge's cheat calls (set once the session is open, cleared before it closes).
std::atomic<Session*> cheat_session{nullptr};

struct Panel {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_Texture* game = nullptr;
    SDL_Texture* sharp = nullptr; // the game at a whole multiple, for sharp fill
    int game_w = 0, game_h = 0;   // the size `game` (and `sharp`) were made for
    SDL_Texture* companion = nullptr;
    SDL_Texture* frame = nullptr; // the frame as drawn for frame_key (its name and the game's size)
    std::string frame_key;
    bool frame_over = false;    // a picture frame: laid over the game, not under it
    SDL_Rect area{};            // where this panel sits in its window
    SDL_Rect game_dest{};       // where the game was last drawn in it (a light gun aims through this)
    SDL_GLContext gl = nullptr; // the renderer's own GL context (none for a software renderer)
    bool owns_window = false;
    TouchMarkTextures marks; // the touch pad's lit finger (frontend/touch_marks.hpp)
};

uint32_t keyboard_buttons(const Uint8* k) {
    uint32_t b = 0;
    if (k[SDL_SCANCODE_X]) {
        b |= A;
    }
    if (k[SDL_SCANCODE_Z]) {
        b |= B;
    }
    if (k[SDL_SCANCODE_RSHIFT] || k[SDL_SCANCODE_BACKSPACE]) {
        b |= Select;
    }
    if (k[SDL_SCANCODE_RETURN]) {
        b |= Start;
    }
    if (k[SDL_SCANCODE_RIGHT]) {
        b |= Right;
    }
    if (k[SDL_SCANCODE_LEFT]) {
        b |= Left;
    }
    if (k[SDL_SCANCODE_UP]) {
        b |= Up;
    }
    if (k[SDL_SCANCODE_DOWN]) {
        b |= Down;
    }
    if (k[SDL_SCANCODE_S]) {
        b |= R;
    }
    if (k[SDL_SCANCODE_A]) {
        b |= L;
    }
    return b;
}

uint32_t controller_buttons(SDL_GameController* c) {
    if (!c) {
        return 0;
    }
    // By name: the runtime's mapping for the RG DS pad names the button
    // labelled A "a", as melonDS and DSCore read it.
    static const std::pair<SDL_GameControllerButton, uint32_t> map[] = {
        {SDL_CONTROLLER_BUTTON_A, A},
        {SDL_CONTROLLER_BUTTON_B, B},
        {SDL_CONTROLLER_BUTTON_BACK, Select},
        {SDL_CONTROLLER_BUTTON_START, Start},
        {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, Right},
        {SDL_CONTROLLER_BUTTON_DPAD_LEFT, Left},
        {SDL_CONTROLLER_BUTTON_DPAD_UP, Up},
        {SDL_CONTROLLER_BUTTON_DPAD_DOWN, Down},
        {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, R},
        {SDL_CONTROLLER_BUTTON_LEFTSHOULDER, L},
        {SDL_CONTROLLER_BUTTON_X, X},
        {SDL_CONTROLLER_BUTTON_Y, Y},
    };
    uint32_t b = 0;
    for (const auto& [button, bit] : map) {
        if (SDL_GameControllerGetButton(c, button)) {
            b |= bit;
        }
    }
    // L2 and R2 are axes to SDL (N64's Z is on L2).
    if (SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 16384) {
        b |= L2;
    }
    if (SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 16384) {
        b |= R2;
    }
    return b;
}

// The GLES context a GPU-drawing libretro core gets (core.hpp's GlHost): made on the top panel's window at the
// core's first frame, beside the panel's own context, and only ever drawn into the core's own framebuffer.
SDL_Window* gpu_core_window = nullptr; // set once the panels are open, when their renderer is GL
SDL_GLContext gpu_core_context = nullptr;
SDL_GLContext gpu_core_share =
    nullptr; // the top panel's context: its textures are the core's too (Core::set_gl_target)
bool gpu_core_shared = false;

bool gpu_core_begin(int major, int minor) {
    if (!gpu_core_window) {
        return false;
    }
    if (!gpu_core_context) {
        int profile = 0, old_major = 0, old_minor = 0;
        SDL_GL_GetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, &profile);
        SDL_GL_GetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, &old_major);
        SDL_GL_GetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, &old_minor);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, major);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, minor);
        if (gpu_core_share) {
            SDL_GL_MakeCurrent(gpu_core_window, nullptr);
            SDL_GL_MakeCurrent(gpu_core_window, gpu_core_share);
            SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1);
            gpu_core_context = SDL_GL_CreateContext(gpu_core_window);
            SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0);
            gpu_core_shared = gpu_core_context != nullptr;
            if (!gpu_core_shared) {
                std::fprintf(stderr, "rgds-play: no context shared with the panel: %s\n", SDL_GetError());
            }
        }
        if (!gpu_core_context) {
            gpu_core_context = SDL_GL_CreateContext(gpu_core_window);
        }
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, profile);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, old_major);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, old_minor);
        if (!gpu_core_context) {
            std::fprintf(stderr, "rgds-play: no GLES %d.%d context for the core: %s\n", major, minor, SDL_GetError());
            gpu_core_window = nullptr;
            return false;
        }
        std::fprintf(stderr, "rgds-play: GLES %d.%d context for the core%s\n", major, minor,
                     gpu_core_shared ? ", shared with the panel" : "");
    }
    // Released first, as use_panel does: SDL's idea of the current context drifts from EGL's on the RG DS.
    SDL_GL_MakeCurrent(gpu_core_window, nullptr);
    return SDL_GL_MakeCurrent(gpu_core_window, gpu_core_context) == 0;
}

void gpu_core_end() {
    SDL_GL_MakeCurrent(gpu_core_window, nullptr);
}

void* gpu_core_proc(const char* name) {
    return SDL_GL_GetProcAddress(name);
}

const GlHost gpu_core_host{gpu_core_begin, gpu_core_end, gpu_core_proc};

bool open_panel(Panel& p, int display, int w, int h, bool fullscreen, const char* title) {
    Uint32 flags = SDL_WINDOW_SHOWN | (fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : SDL_WINDOW_RESIZABLE);
    p.window = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED_DISPLAY(display), SDL_WINDOWPOS_CENTERED_DISPLAY(display),
                                w, h, flags);
    if (!p.window) {
        return false;
    }
    p.renderer = SDL_CreateRenderer(p.window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!p.renderer) {
        p.renderer = SDL_CreateRenderer(p.window, -1, 0);
    }
    p.owns_window = true;
    SDL_RendererInfo info{};
    if (p.renderer && SDL_GetRendererInfo(p.renderer, &info) == 0 && info.name && std::strstr(info.name, "opengl")) {
        p.gl = SDL_GL_GetCurrentContext(); // a new GL renderer leaves its context current
    }
    return p.renderer != nullptr;
}

// A panel texture's name in GL, with the panel's context current; 0 when its renderer can't say.
unsigned gl_texture_name(SDL_Texture* texture) {
    static const auto get = reinterpret_cast<void (*)(unsigned, int*)>(SDL_GL_GetProcAddress("glGetIntegerv"));
    if (!get || !texture || SDL_GL_BindTexture(texture, nullptr, nullptr) != 0) {
        return 0;
    }
    int name = 0;
    get(0x8069, &name); // GL_TEXTURE_BINDING_2D
    SDL_GL_UnbindTexture(texture);
    return unsigned(name);
}

// Two windows, one GL context each, drawn from one thread: on the RG DS (Mali,
// Wayland) SDL's idea of the current context drifts from EGL's, and a panel's
// texture uploads and draws land in the other panel's context (the bottom
// panel kept its first picture for a whole race). Before touching a panel its
// context is bound for real: released, then made current.
void use_panel(const Panel& p) {
    if (!p.gl) {
        return;
    }
    SDL_GL_MakeCurrent(p.window, nullptr);
    SDL_GL_MakeCurrent(p.window, p.gl);
}

// Under RG DS Core, Weston puts a window on a panel by its app id, the roles
// the launcher's own windows use (org.rgds.top, org.rgds.bottom). Without one
// both windows can land on the same panel.
bool set_panel_role(SDL_Window* window, const char* role) {
#ifdef __linux__
    SDL_SysWMinfo info{};
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(window, &info) || info.subsystem != SDL_SYSWM_WAYLAND || !info.info.wl.xdg_toplevel) {
        return false;
    }
    void* client = dlopen("libwayland-client.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!client) {
        return false;
    }
    using Marshal = void (*)(void*, unsigned int, ...);
    auto marshal = reinterpret_cast<Marshal>(dlsym(client, "wl_proxy_marshal"));
    if (marshal) {
        marshal(info.info.wl.xdg_toplevel, 3, role); // xdg_toplevel.set_app_id
    }
    dlclose(client);
    return marshal != nullptr;
#else
    (void)window;
    (void)role;
    return false;
#endif
}

SDL_Rect fit_rect(const SDL_Rect& area, int w, int h, bool whole) {
    double s = std::min(double(area.w) / w, double(area.h) / h);
    if (whole && s >= 1) {
        s = std::floor(s);
    }
    int dw = int(w * s), dh = int(h * s);
    return {area.x + (area.w - dw) / 2, area.y + (area.h - dh) / 2, dw, dh};
}

// The bridge's way to have a screen filter shade the game picture at whatever
// size it is (rgds_play_screen, named once per texture): null where the bridge
// has none, and a filter then shades only the game's whole picture.
using NameScreen = void (*)(SDL_Texture*);

NameScreen play_screen() {
#ifdef __linux__
    static auto name = reinterpret_cast<NameScreen>(dlsym(RTLD_DEFAULT, "rgds_play_screen"));
    return name;
#else
    return nullptr;
#endif
}

// Game and companion textures live on both panels (a texture belongs to one
// renderer), so swapping the screens is a choice of what each draws.
// The game's textures follow its picture's size: a Game Boy HUD band moving
// to the second screen makes it shorter for as long as it is there.
void make_game_textures(Panel& p, int gw, int gh) {
    if (p.game) {
        SDL_DestroyTexture(p.game);
    }
    if (p.sharp) {
        SDL_DestroyTexture(p.sharp);
    }
    p.sharp = nullptr;
    p.game_w = gw;
    p.game_h = gh;
    p.game = SDL_CreateTexture(p.renderer, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, gw, gh);
    SDL_SetTextureScaleMode(p.game, SDL_ScaleModeNearest);
    if (NameScreen name = play_screen(); name && p.game) {
        name(p.game);
    }
    if (SDL_RenderTargetSupported(p.renderer)) {
        SDL_Rect dest = fit_rect(p.area, gw, gh, false);
        int k = std::max(1, (dest.w + gw - 1) / gw); // 640 wide: 3x
        p.sharp = SDL_CreateTexture(p.renderer, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_TARGET, gw * k, gh * k);
        if (p.sharp) {
            SDL_SetTextureScaleMode(p.sharp, SDL_ScaleModeLinear);
        }
    }
}

void make_textures(Panel& p, int gw, int gh, int cw, int ch) {
    make_game_textures(p, gw, gh);
    p.companion = SDL_CreateTexture(p.renderer, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, cw, ch);
}

// A screen filter chosen in RG DS Core's menu: the bridge's pass replaces the
// plain draw of the game texture (rgds_shader_live answers which one).
bool shader_live() {
#ifdef __linux__
    static auto live = reinterpret_cast<int (*)()>(dlsym(RTLD_DEFAULT, "rgds_shader_live"));
    return live && live() > 0;
#else
    return false;
#endif
}

// The game's rumble (0-1), to the motor through RG DS Core's bridge, which
// holds the user's Game rumble setting. Nothing happens outside RG DS Core.
void rumble(float level) {
#ifdef __linux__
    static auto motor = reinterpret_cast<void (*)(int)>(dlsym(RTLD_DEFAULT, "rgds_rumble"));
    static int last = 0;
    const int percent = int(level * 100 + .5f);
    // Each frame while it runs (the bridge re-arms a short effect), once when it stops.
    if (motor && (percent || last)) {
        motor(percent);
    }
    last = percent;
#else
    (void)level;
#endif
}

// The frame in use: a built-in style, or a picture loaded from the frames folder.
struct FrameChoice {
    std::string name = "off";
    int style = FrameOff;
    PictureFrame picture;

    bool active() const { return style != FrameOff || !picture.px.empty(); }
};

FrameChoice choose_frame(const std::string& name, const std::string& folder, const std::string& system) {
    FrameChoice f;
    int style = parse_frame(name, system);
    if (style >= 0) {
        f.style = style;
        f.name = name;
        return f;
    }
    std::string error;
    if (!folder.empty() && load_picture_frame(folder + "/" + name + ".png", f.picture, error)) {
        f.name = name;
    } else {
        std::fprintf(stderr, "rgds-play: frame %s not used: %s\n", name.c_str(),
                     error.empty() ? "no frames folder" : error.c_str());
    }
    return f;
}

// drawn: the core has put this frame in the panel's texture itself (Core::set_gl_target).
void draw_game(Panel& p, const Picture& game, int fit, const FrameChoice& frame, const Font& font, bool drawn = false) {
    if (game.w != p.game_w || game.h != p.game_h) {
        make_game_textures(p, game.w, game.h);
    }
    if (!drawn) {
        SDL_UpdateTexture(p.game, nullptr, game.px, game.stride * 4);
    }
    // Use a 4:3 display size for layout only. The texture keeps every source pixel, including hi-res SNES modes.
    const int w = fit == FitFourThree ? 320 : game.w;
    const int h = fit == FitFourThree ? 240 : game.h;
    SDL_Rect dest = fit_rect(p.area, w, h, fit == FitInteger);
    bool sharp = fit == FitSharp || fit == FitFourThree, smooth = fit == FitSmooth;
    SDL_Texture* over = nullptr;
    if (frame.active()) {
        const bool picture = frame.style == FrameOff;
        FrameLayout layout = picture ? picture_layout(frame.picture, p.area.w, p.area.h, w, h)
                                     : frame_layout(p.area.w, p.area.h, w, h, frame.style);
        const std::string key = frame.name + "@" + std::to_string(w) + "x" + std::to_string(h);
        if (p.frame_key != key) {
            Canvas drawn(p.area.w, p.area.h);
            if (picture) {
                draw_picture_frame(drawn, frame.picture);
            } else {
                draw_frame(drawn, layout, frame.style, font);
            }
            if (!p.frame) {
                p.frame = SDL_CreateTexture(p.renderer, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, p.area.w,
                                            p.area.h);
            }
            if (p.frame) {
                SDL_UpdateTexture(p.frame, nullptr, drawn.data(), p.area.w * 4);
                SDL_SetTextureBlendMode(p.frame, picture ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
            }
            p.frame_key = key;
            p.frame_over = picture;
        }
        if (p.frame) {
            if (p.frame_over) {
                over = p.frame;
            } else {
                SDL_RenderCopy(p.renderer, p.frame, nullptr, &p.area);
            }
            dest = {p.area.x + layout.x, p.area.y + layout.y, layout.w, layout.h};
            sharp = fit == FitFourThree || !layout.whole;
            smooth = false;
        }
    }
    if (sharp && p.sharp && !shader_live() && SDL_SetRenderTarget(p.renderer, p.sharp) == 0) {
        SDL_SetTextureScaleMode(p.game, SDL_ScaleModeNearest);
        SDL_RenderCopy(p.renderer, p.game, nullptr, nullptr);
        SDL_SetRenderTarget(p.renderer, nullptr);
        SDL_RenderCopy(p.renderer, p.sharp, nullptr, &dest);
    } else {
        SDL_SetTextureScaleMode(p.game, smooth ? SDL_ScaleModeLinear : SDL_ScaleModeNearest);
        SDL_RenderCopy(p.renderer, p.game, nullptr, &dest);
    }
    if (over) {
        SDL_RenderCopy(p.renderer, over, nullptr, &p.area);
    }
    p.game_dest = dest;
}

int parse_fit(const std::string& s) {
    if (s == "4:3") {
        return FitFourThree;
    }
    return s == "integer" ? FitInteger : s == "smooth" || s == "fill" ? FitSmooth : FitSharp;
}

int parse_second(const std::string& s) {
    return s == "off"        ? SecondOff
           : s == "swap"     ? SecondSwap
           : s == "info"     ? SecondInfo
           : s == "keyboard" ? SecondKeyboard
                             : SecondCompanion;
}

const char* fit_name(int f) {
    if (f == FitFourThree) {
        return "4:3";
    }
    return f == FitInteger ? "whole pixels" : f == FitSmooth ? "smooth fill" : "sharp fill";
}

const char* second_name(int s) {
    return s == SecondOff        ? "off"
           : s == SecondSwap     ? "swapped"
           : s == SecondInfo     ? "info"
           : s == SecondKeyboard ? "keyboard"
                                 : "companion";
}

// The dock's brightness for the second screen, kept between sessions.
int read_brightness(const std::string& path) {
    std::ifstream f(path);
    std::string line;
    while (std::getline(f, line)) {
        if (line.rfind("brightness=", 0) == 0) {
            return std::atoi(line.c_str() + 11);
        }
    }
    return 100;
}

void write_brightness(const std::string& path, int percent) {
    std::string error;
    const std::string text = "brightness=" + std::to_string(percent) + "\n";
    if (!write_file_atomic(path, std::vector<uint8_t>(text.begin(), text.end()), error)) {
        std::fprintf(stderr, "rgds-play: second screen brightness not kept: %s\n", error.c_str());
    }
}

// The runtime's own triggers beside the control file, as the Anbernic button
// and the home shortcut write them: ".game-menu" opens the game menu, ".menu"
// the game switcher, ".home" saves and returns home (runtime/game_menu.py).
bool ask_runtime(const char* trigger) {
    const char* control = std::getenv("RGDS_CONTROL_FILE");
    if (!control || !*control) {
        return false;
    }
    const std::string text = std::to_string(SDL_GetTicks()) + "\n";
    std::string error;
    return write_file_atomic(std::string(control) + trigger, std::vector<uint8_t>(text.begin(), text.end()), error);
}

// RGDS_PLAY_INPUT: the buttons from each listed frame on.
std::map<uint64_t, uint32_t> read_inputs(const char* path) {
    std::map<uint64_t, uint32_t> inputs;
    std::ifstream f(path);
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream in(line);
        uint64_t frame;
        std::string keys;
        uint32_t buttons;
        if (in >> frame >> keys && parse_buttons(keys, buttons)) {
            inputs[frame] = buttons;
        }
    }
    return inputs;
}

// One panel as it will be presented, into a canvas (RGDS_PLAY_SHOTS).
bool read_panel(const Panel& p, Canvas& out) {
    SDL_Rect area = p.area;
    out = Canvas(area.w, area.h);
    return SDL_RenderReadPixels(p.renderer, &area, SDL_PIXELFORMAT_ABGR8888, out.data(), area.w * 4) == 0;
}

} // namespace

// Called by the RG DS bridge (dlsym) when the in-game menu changes the view.
// fit: 0 sharp, 1 whole pixels, 2 smooth, 3 for 4:3; second: 0 companion, 1 off, 2 swap, 3 info;
// frame: a built-in style's name or a picture frame's (taken up between frames;
// a picture that cannot be read is logged and drawn as no frame).
extern "C" __attribute__((visibility("default"))) int rgds_play_set_graphics(int fit, int second, const char* frame) {
    if (fit < 0 || fit > FitFourThree || second < 0 || second > 4 || !frame || !*frame || std::strlen(frame) > 64 ||
        std::strchr(frame, '/') || frame[0] == '.') {
        return 0;
    }
    {
        std::lock_guard<std::mutex> guard(wanted_frame_lock);
        wanted_frame = frame;
    }
    wanted_fit = fit;
    wanted_second = second;
    return 1;
}

// Called by the bridge for a game that can't be saved mid-play (Flash): on 1 the player writes the game's own saves,
// pauses its sound and lets go of the panels (SDL_KMSDRM_PARK) and of its log, and idles until the supervisor stops
// it; on 0 it takes them back and goes on where the game was. `log`: a path the log goes to from then on (a FIFO the
// new supervisor reads), or null. rgds_play_parked says when the loop has done it.
extern "C" __attribute__((visibility("default"))) int rgds_play_park(int on, const char* log) {
    if (on != 0 && on != 1) {
        return 0;
    }
    {
        std::lock_guard<std::mutex> guard(wanted_frame_lock);
        wanted_park_log = log && *log == '/' ? log : "";
    }
    wanted_park = on;
    return 1;
}

extern "C" __attribute__((visibility("default"))) int rgds_play_parked() {
    return park_state.load();
}

// Called by the bridge when the in-game menu changes the colours (ui/colour.hpp).
extern "C" __attribute__((visibility("default"))) int rgds_play_set_color(int palette, int correction) {
    if (palette < 0 || palette >= play::palette_count() || correction < 0 || correction >= play::correction_count()) {
        return 0;
    }
    wanted_colours = palette * 16 + correction;
    return 1;
}

// Rewind, called by the bridge as for DSCore's (rgds_rewind_* in its frontend, docs/REWIND.md#how-it-works): the game
// menu's Rewind screen lists the session's moments, has one loaded for a look, then plays from one or goes back.
namespace {
// Nothing thrown gets out to the bridge (out of memory, say): the menu hears "no" and the game goes on.
template <class F, class R> R rewind_safely(F&& f, R failed) {
    try {
        return f();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "play: rewind: %s\n", e.what());
    } catch (...) {
        std::fprintf(stderr, "play: rewind: failed\n");
    }
    return failed;
}
} // namespace

extern "C" __attribute__((visibility("default"))) unsigned rgds_rewind_open() {
    return rewind_safely(
        [] {
            Session* s = cheat_session.load();
            return s ? s->menu_rewind_open() : 0u;
        },
        0u);
}

extern "C" __attribute__((visibility("default"))) int rgds_rewind_count() {
    Session* s = cheat_session.load();
    return s ? int(s->timeline().size()) : 0;
}

extern "C" __attribute__((visibility("default"))) int rgds_rewind_moment(int index, unsigned* id, unsigned* parent,
                                                                         unsigned long long* position, int* w, int* h,
                                                                         const uint32_t** px) {
    return rewind_safely(
        [&] {
            Session* s = cheat_session.load();
            if (!s || index < 0) {
                return 0;
            }
            const auto ids = s->timeline().ids();
            if (size_t(index) >= ids.size()) {
                return 0;
            }
            const Moment* m = s->timeline().find(ids[size_t(index)]);
            if (!m) {
                return 0;
            }
            if (id) {
                *id = m->id;
            }
            if (parent) {
                *parent = m->parent;
            }
            if (position) {
                *position = m->position;
            }
            if (w) {
                *w = m->thumb.w;
            }
            if (h) {
                *h = m->thumb.h;
            }
            if (px) {
                *px = m->thumb.px.empty() ? nullptr : m->thumb.px.data();
            }
            return 1;
        },
        0);
}

extern "C" __attribute__((visibility("default"))) double rgds_rewind_rate() {
    Session* s = cheat_session.load();
    return s ? s->timeline().frame_rate() : 60.0;
}

extern "C" __attribute__((visibility("default"))) int rgds_rewind_show(unsigned id, int* screens, int* w, int* h,
                                                                       const uint32_t** px) {
    return rewind_safely(
        [&] {
            Session* s = cheat_session.load();
            Picture shown;
            if (!s || !s->menu_rewind_show(id, shown) || !shown.px) {
                return 0;
            }
            if (screens) {
                *screens = 1;
            }
            if (w) {
                *w = shown.w;
            }
            if (h) {
                *h = shown.h;
            }
            if (px) {
                *px = shown.px;
            }
            return 1;
        },
        0);
}

extern "C" __attribute__((visibility("default"))) int rgds_rewind_jump(unsigned id, int play) {
    return rewind_safely(
        [&] {
            Session* s = cheat_session.load();
            return s && s->menu_rewind_jump(id, play != 0) ? 1 : 0;
        },
        0);
}

// Cheats, called by the bridge as for DSCore's (rgds_cheat_* in its frontend): from its event hook on the main
// thread between frames, so a switch is applied to the core before the call returns. Codes have no groups here.
extern "C" __attribute__((visibility("default"))) int rgds_cheat_count() {
    Session* s = cheat_session.load();
    return s ? int(s->cheats().codes().size()) : 0;
}

extern "C" __attribute__((visibility("default"))) int rgds_cheat_group_count() {
    return 0;
}

extern "C" __attribute__((visibility("default"))) int rgds_cheat_group(int, const char**, int*) {
    return 0;
}

extern "C" __attribute__((visibility("default"))) int
rgds_cheat_entry(int index, const char** name, const char** description, int* group, int* state) {
    Session* s = cheat_session.load();
    if (!s || index < 0 || size_t(index) >= s->cheats().codes().size()) {
        return 0;
    }
    const play::CheatCode& c = s->cheats().codes()[size_t(index)];
    if (name) {
        *name = c.name.c_str();
    }
    if (description) {
        *description = c.description.c_str();
    }
    if (group) {
        *group = -1;
    }
    if (state) {
        *state = c.on ? 1 : 0;
    }
    return 1;
}

extern "C" __attribute__((visibility("default"))) int rgds_set_cheat(int index, int on) {
    Session* s = cheat_session.load();
    if (!s || index < 0 || on < 0 || on > 1) {
        return 0;
    }
    return s->set_cheat(size_t(index), on != 0) ? 1 : 0;
}

int main(int argc, char** argv) {
    // rgds-play --unpack ARCHIVE FOLDER .nds,.dsi: the game in a .zip or .7z unpacked under FOLDER, its path printed
    // (runtime/emulators.py, for a DS game in a .7z: mGBA's archive reader is the image's only one for 7z).
    if (argc == 5 && std::string(argv[1]) == "--unpack") {
        std::vector<std::string> extensions;
        for (std::string list = argv[4]; !list.empty();) {
            const size_t comma = list.find(',');
            extensions.push_back(list.substr(0, comma));
            list = comma == std::string::npos ? "" : list.substr(comma + 1);
        }
        std::string error;
        const std::string game = play::unpack_game(argv[2], extensions, argv[3], error);
        if (game.empty()) {
            std::fprintf(stderr, "rgds-play: %s\n", error.c_str());
            return 1;
        }
        std::printf("%s\n", game.c_str());
        return 0;
    }
    SessionOptions o;
    if (const char* rewind = std::getenv("RGDS_PLAY_REWIND"); rewind && std::string(rewind) == "0") {
        o.rewind = false;
    }
    int fit = FitSharp, second = SecondCompanion;
    std::string frame_choice = "off", frames_folder, palette_choice = "default", colour_choice = "off";
    int frameskip = -1; // -1: the core's own default
    std::string achievements_account, achievements_helper, achievements_badges, achievements_list;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string {
            return i + 1 < argc ? argv[++i] : "";
        };
        if (a == "--rom") {
            o.rom = next();
        } else if (a == "--data") {
            o.data_root = next();
        } else if (a == "--profiles") {
            o.profile_dirs.push_back(next());
        } else if (a == "--fonts") {
            o.font_dir = next();
        } else if (a == "--preferences") {
            o.preferences = next();
        } else if (a == "--core") {
            o.core_library = next();
        } else if (a == "--system") {
            o.system = next();
        } else if (a == "--system-dir") {
            o.system_dir = next();
        } else if (a == "--art") {
            o.art_dir = next();
        } else if (a == "--save-source") {
            o.save_sources.push_back(next());
        } else if (a == "--no-save-import") {
            o.import_saves = false;
        } else if (a == "--shared-cheats") {
            o.shared_cheats = next();
        } else if (a == "--fit") {
            fit = parse_fit(next());
        } else if (a == "--second") {
            second = parse_second(next());
        } else if (a == "--frame") {
            frame_choice = next();
        } else if (a == "--frames") {
            frames_folder = next();
        } else if (a == "--palette") {
            palette_choice = next();
        } else if (a == "--colour") {
            colour_choice = next();
        } else if (a == "--frameskip") {
            frameskip = std::clamp(std::atoi(next().c_str()), -1, 3);
        } else if (a == "--swap") {
            second = SecondSwap;
        } else if (a == "--no-companion") {
            second = SecondOff;
        } else if (a == "--achievements") {
            achievements_account = next();
        } else if (a == "--achievements-helper") {
            achievements_helper = next();
        } else if (a == "--achievements-badges") {
            achievements_badges = next();
        } else if (a == "--achievements-list") {
            achievements_list = next();
        } else {
            std::fprintf(stderr, "rgds-play: unknown argument %s\n", a.c_str());
            return 2;
        }
    }
    if (o.rom.empty() || o.data_root.empty()) {
        std::fprintf(stderr, "usage: rgds-play --rom GAME --data DIR [--profiles DIR] [--fonts DIR]\n");
        return 2;
    }
    // The game menu's Frameskip, for PPSSPP: put before any options the environment gives, so those still win.
    if (o.system == "psp" && frameskip >= 0) {
        std::string options = "ppsspp_frameskip=" + std::to_string(frameskip) +
                              ";ppsspp_auto_frameskip=" + (frameskip > 0 ? "enabled" : "disabled");
        if (const char* extra = std::getenv("RGDS_PLAY_CORE_OPTIONS"); extra && *extra) {
            options += std::string(";") + extra;
        }
        setenv("RGDS_PLAY_CORE_OPTIONS", options.c_str(), 1);
    }
    const char* core_env = std::getenv("RGDS_CORE");
    const bool bridged = core_env && *core_env; // RG DS Core runs us, with its shared menu
    const char* slot_env = std::getenv("RGDS_STATE_SLOT");
    const std::string state_slot = slot_env ? slot_env : "";
    std::signal(SIGTERM, request_stop);
    std::signal(SIGINT, request_stop);
    std::signal(SIGHUP, request_stop);
    // The log is a pipe the supervisor reads; a game parked behind Home outlives that supervisor.
    std::signal(SIGPIPE, SIG_IGN);
    Session session;

    struct CheatsClosed { // before the session goes, whichever way main returns

        ~CheatsClosed() { cheat_session = nullptr; }
    } cheats_closed;

    std::string error;
    set_gl_host(&gpu_core_host);
    if (!session.open(o, error)) {
        std::fprintf(stderr, "rgds-play: %s\n", error.c_str());
        // What the launcher shows instead of "LAUNCH ERROR 1" (src/launcher/game_launch.hpp).
        std::string written;
        write_file_atomic(o.data_root + "/launch-message.txt", std::vector<uint8_t>(error.begin(), error.end()),
                          written);
        return 1;
    }
    cheat_session = &session;
    // Auto-load: the checkpoint the runtime put in the state slot, before the
    // first frame, so the game never shows its boot first (melonDS does the same).
    if (const char* native = std::getenv("RGDS_NATIVE_AUTOLOAD");
        native && std::string(native) == "1" && !state_slot.empty()) {
        std::string why;
        bool ok = session.load_state_file(state_slot, why);
        std::fprintf(stderr, "rgds-play: auto-load %s%s\n",
                     ok ? "from " : "skipped: ", ok ? state_slot.c_str() : why.c_str());
    }
    if (!achievements_account.empty()) {
        AchievementOptions ra;
        std::string why;
        if (!read_achievement_account(achievements_account, ra.user, ra.token)) {
            why = "no sign-in in " + achievements_account;
        } else if (achievements_helper.empty()) {
            why = "no --achievements-helper";
        } else {
            const char* python = std::getenv("RGDS_RA_PYTHON");
            ra.helper = {python && *python ? python : "python3", "-B", achievements_helper, "serve"};
            if (!achievements_badges.empty()) {
                ra.helper.insert(ra.helper.end(), {"--badges", achievements_badges});
            } else {
                ra.helper.insert(ra.helper.end(), {"--badges", o.data_root + "/achievements/badges"});
            }
            ra.badges = achievements_badges.empty() ? o.data_root + "/achievements/badges" : achievements_badges;
            ra.list_path = achievements_list;
            const char* version = std::getenv("RGDS_VERSION");
            if (version && *version) {
                ra.client_version = version;
            }
            session.start_achievements(ra, why);
        }
        if (!why.empty()) {
            std::fprintf(stderr, "rgds-play: RetroAchievements off: %s\n", why.c_str());
        }
    }
    std::fprintf(stderr, "rgds-play: %s %s \"%s\", companion profile: %s%s\n", session.core().system(),
                 session.core().game_code().c_str(), session.title().c_str(),
                 session.profile() ? session.profile()->file.c_str() : "none", bridged ? ", RG DS Core menu" : "");

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "rgds-play: SDL: %s\n", SDL_GetError());
        return 1;
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    Panel upper, lower; // the physical panels: display 0 is the top one
    const bool two = SDL_GetNumVideoDisplays() >= 2;
    const char* driver = SDL_GetCurrentVideoDriver();
    const bool wayland = driver && std::strcmp(driver, "wayland") == 0;
    std::fprintf(stderr, "rgds-play: video %s, %d displays\n", driver ? driver : "none", SDL_GetNumVideoDisplays());
    for (int i = 0; i < SDL_GetNumVideoDisplays(); ++i) {
        SDL_Rect b{};
        SDL_GetDisplayBounds(i, &b);
        const char* name = SDL_GetDisplayName(i);
        std::fprintf(stderr, "rgds-play: display %d %s at %d,%d %dx%d\n", i, name ? name : "?", b.x, b.y, b.w, b.h);
    }
    int pw = 640, ph = 480;
    if (two) {
        if (!open_panel(upper, 0, pw, ph, true, "RG DS Play") ||
            !open_panel(lower, 1, pw, ph, true, "RG DS Play second screen")) {
            std::fprintf(stderr, "rgds-play: window: %s\n", SDL_GetError());
            return 1;
        }
        if (wayland &&
            !(set_panel_role(upper.window, "org.rgds.top") && set_panel_role(lower.window, "org.rgds.bottom"))) {
            std::fprintf(stderr, "rgds-play: could not give the windows their panels\n");
        }
        int w, h;
        SDL_GetRendererOutputSize(upper.renderer, &w, &h);
        upper.area = {0, 0, w, h};
        SDL_GetRendererOutputSize(lower.renderer, &w, &h);
        lower.area = {0, 0, w, h};
        pw = w;
        ph = h;
    } else {
        if (!open_panel(upper, 0, pw, ph * 2, false, "RG DS Play")) {
            std::fprintf(stderr, "rgds-play: window: %s\n", SDL_GetError());
            return 1;
        }
        SDL_RenderSetLogicalSize(upper.renderer, pw, ph * 2);
        lower.window = upper.window;
        lower.renderer = upper.renderer;
        upper.area = {0, 0, pw, ph};
        lower.area = {0, ph, pw, ph};
    }
    // The second screen is laid out at 640x480 whatever the panel, as the launcher's is: on an RG DS Plus
    // (1024x768) the companion's canvas is drawn at the panel's own pixels with everything 1.6x as big (ui/canvas.hpp),
    // so it is the RG DS's size on the glass and as sharp as the panel. Its touches come in layout units.
    const int lw = 640, lh = 480;
    const float lk = std::min(float(pw) / lw, float(ph) / lh);
    if (upper.gl) {
        gpu_core_window = upper.window;
    }
    // The PSP's, N64's, Dreamcast's, Saturn's, Flash's and mkxp-z's frames go straight into the game panel's texture (Mario Kart 64's
    // frame on the main thread: 7 ms read back, about 2 this way; a Flash picture 15-30 ms read back on the RG DS);
    // RGDS_PLAY_DIRECT=0 or 1 says so for any GPU core. The core's context shares the textures of the panel the game
    // starts on (set below, once the screens are settled); on the other one its frames are read back.
    const char* direct_env = std::getenv("RGDS_PLAY_DIRECT");
    const bool gpu_direct = direct_env
                                ? *direct_env == '1'
                                : o.system == "ps2" || o.system == "psp" || o.system == "n64" || o.system == "dc" ||
                                      o.system == "saturn" || o.system == "flash" || o.system == "mkxpz";
    Panel* gpu_panel = &upper; // the panel whose texture the core's frames go into
    Picture first = session.game();
    use_panel(upper);
    make_textures(upper, first.w, first.h, int(std::lround(lw * lk)), int(std::lround(lh * lk)));
    if (lower.renderer != upper.renderer) {
        use_panel(lower);
        make_textures(lower, first.w, first.h, int(std::lround(lw * lk)), int(std::lround(lh * lk)));
    } else {
        // Game textures of its own (the Virtual Boy's 3D draws a picture on each panel), the companion's shared.
        make_game_textures(lower, first.w, first.h);
        lower.companion = upper.companion;
    }
    FrameChoice frame = choose_frame(frame_choice, frames_folder, session.core().system());
    Colour colour;
    colour.set(session.core(), parse_palette(palette_choice), parse_correction(colour_choice));
    if (session.companion()) {
        session.companion()->set_colour(colour);
    }
    // A light-gun game is played by touching it: it starts on the touch screen.
    // A light gun or a mouse game is played on the touch screen: it starts there, a finger aims or draws.
    // ScummVM and Flash games are played by touch too, but on the top screen (below).
    const bool lightgun = session.profile() ? session.profile()->lightgun || session.profile()->mouse
                                            : o.system == "scummvm" || o.system == "flash" || o.system == "easyrpg";
    // The keyboard first (ZX, C64): the companion, opened on the keyboard until the game's own view is switched back
    // to (a game remembers what it was left on, so that wins at the start; picking it in the menu overrides).
    // The Virtual Boy has that place on the Second screen picker for its 3D instead: the right eye on the second screen,
    // drawn as the game is (fit, frame), so the two pictures match; the game itself is the left eye.
    const bool stereo_game = o.system == "vb";
    bool keyboard_first = second == SecondKeyboard && !stereo_game;
    bool stereo = second == SecondKeyboard && stereo_game;
    if (second == SecondKeyboard) {
        second = SecondCompanion;
    }
    if (session.companion() && keyboard_first) {
        session.companion()->set_keyboard_first(true, false);
    }
    // A Flash or ScummVM game stays on the top screen, the big picture, touched there; the touch pad and keyboard
    // below, with the dock's menu button, as every other system has it.
    if (lightgun && second == SecondCompanion && o.system != "flash" && o.system != "scummvm" &&
        o.system != "easyrpg") {
        second = SecondSwap;
    }
    // A tall game is one screen over both panels, the upper half above: swapped, its halves would stand upside down.
    // Its upper half is drawn as the lower one is, filling the panel with no frame (a frame or whole pixels would
    // size the halves apart, and they must meet at the hinge).
    const bool tall = session.companion() && session.companion()->tall_screen();
    if (tall && second == SecondSwap) {
        second = SecondCompanion;
    }
    const FrameChoice no_frame;
    // A game starting on the touch screen (swapped) shares the lower panel's textures instead.
    if (second == SecondSwap && lower.gl && lower.window) {
        gpu_panel = &lower;
        gpu_core_window = lower.window;
    }
    if (gpu_panel->gl && gpu_direct) {
        gpu_core_share = gpu_panel->gl;
    }
    std::fprintf(stderr, "rgds-play: game screen %s, second screen %s, frame %s\n", fit_name(fit),
                 stereo ? "3d" : second_name(second), frame.name.c_str());

    SDL_AudioSpec want{}, have{};
    want.freq = 48000;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 512;
    SDL_AudioDeviceID audio = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    SDL_AudioStream* stream = nullptr;
    unsigned stream_rate = 0;
    if (audio) {
        stream_rate = session.audio_rate();
        stream = SDL_NewAudioStream(AUDIO_S16SYS, 2, int(stream_rate), have.format, have.channels, have.freq);
        SDL_PauseAudioDevice(audio, 0);
        std::fprintf(stderr, "rgds-play: sound %d Hz, %d channels, %d-sample periods (game %u Hz)%s\n", have.freq,
                     have.channels, have.samples, stream_rate, stream ? "" : ", but no converter");
    } else {
        std::fprintf(stderr, "rgds-play: no sound: %s\n", SDL_GetError());
    }
    const bool debug = std::getenv("RGDS_PLAY_DEBUG") != nullptr;
#ifdef __linux__
    // RGDS_PLAY_CPU=N (RG DS OS): the main loop, which runs the core and draws, gets a core of its own at
    // round-robin priority; the threads already started (SDL's audio) keep the session's CPUs.
    if (const char* pin = std::getenv("RGDS_PLAY_CPU"); pin && *pin) {
        cpu_set_t set;
        CPU_ZERO(&set);
        CPU_SET(std::atoi(pin), &set);
        if (sched_setaffinity(0, sizeof set, &set) != 0) {
            std::perror("rgds-play: sched_setaffinity");
        }
        sched_param sp{};
        sp.sched_priority = 5;
        if (sched_setscheduler(0, SCHED_RR, &sp) != 0) {
            std::perror("rgds-play: sched_setscheduler");
        }
    }
#endif
    int peak = 0;
    const Uint32 target_queue = Uint32(have.freq / 20) * 4; // 50 ms of stereo s16
    const bool self_paced = o.system == "psp";
    // Flycast keeps the game's time too: its emulation thread runs on its own and drops a drawn frame when the game
    // falls behind (package patch 0007), so its sound arrives at the game's rate whatever this loop does. Steering the
    // queue by holding a frame back then never empties it: one picture in twenty was repeated for as long as the
    // queue stayed full (Crazy Taxi at 57 pictures a second, menus included). So for the Dreamcast frames are owed by
    // the clock alone and sound that arrives too late is dropped. Not one frame a pass as for the PSP: a pass that
    // missed a refresh has to run two (tried: 50 pictures a second in the drive instead of 57).
    // RGDS_PLAY_PACED says so for any core: 0 steered by the sound queue, 1 one frame a pass, 2 by the clock alone.
    const char* paced_env = std::getenv("RGDS_PLAY_PACED");
    const int pacing = paced_env ? std::atoi(paced_env) : self_paced ? 1 : o.system == "dc" ? 2 : 0;
    const bool core_paced = pacing == 1;
    const char* limit_env = std::getenv("RGDS_PLAY_FRAME_LIMIT");
    const int limit_mode = limit_env ? std::atoi(limit_env) : 1;
    const bool frame_limit = limit_mode != 0;
    // 2: frames may make up for a slow one, up to this many behind. A PS2 game that draws every third frame does nearly
    // all its work in that one; holding the two light ones to a whole refresh each lost what the heavy one overran.
    const int limit_debt = limit_mode == 2 ? 6 : 2;
    double limit_at = 0; // when the next self-paced frame may start, in seconds of the performance counter
    double pass_at = 0;  // when the last self-paced frame started, same clock
    // RGDS_PLAY_STRETCH=1: a self-paced game that runs slow plays its sound slower at the same pitch instead of leaving
    // gaps in it (time_stretch.hpp).
    const char* stretch_env = std::getenv("RGDS_PLAY_STRETCH");
    std::optional<TimeStretch> stretch;
    if (stream && core_paced && stretch_env && std::atoi(stretch_env) != 0) {
        stretch.emplace(stream_rate);
    }
    // Enough stays queued for two slow frames in a row (60-75 ms each in Vice City's traffic). Above 1 the setting is how
    // many milliseconds that is.
    const int stretch_ms = stretch_env ? std::atoi(stretch_env) : 0;
    SoundPace sound_pace(stretch_ms > 1 ? std::clamp(stretch_ms, 60, 250) / 1000.0 : 0.16);
    std::vector<int16_t> stretched;
    double sound_at = 0;                      // when the last sound was made, in seconds of the performance counter
    int gaps = 0;                             // debug: passes that found nothing left to play
    double game_time = 0, game_time_from = 0; // debug: the game's time by its sound, and when that count began

    // On its own on the RG DS the pad is read and grabbed directly. Under RG
    // DS Core it stays shared: the runtime watches it for Home.
    EvdevPad device_pad;
    if (!bridged && device_pad.open()) {
        std::fprintf(stderr, "rgds-play: buttons from %s (grabbed)\n", device_pad.path().c_str());
    }
    SDL_GameController* pad = nullptr;
    for (int i = 0; i < SDL_NumJoysticks() && !pad && !device_pad.active(); ++i) {
        if (SDL_IsGameController(i)) {
            pad = SDL_GameControllerOpen(i);
        }
    }
    // The handheld's second key device reports some buttons as letters: with
    // the RG DS pad in use (grabbed, or the runtime's mapping), keys are ignored.
    const bool keyboard = !device_pad.active() && !bridged;
    // The sticks as buttons (Controls' stick rows), read again when the game menu's Controls page saves.
    StickButtons stick_buttons;
    const bool stick_as_buttons = !system_has_stick(session.core().system());
    const char* controls_global_env = std::getenv("RGDS_CONTROLS_GLOBAL");
    const char* controls_local_env = std::getenv("RGDS_CONTROLS_FILE");
    const std::string controls_global = controls_global_env ? controls_global_env : "",
                      controls_local = controls_local_env ? controls_local_env : "";
    std::pair<std::filesystem::file_time_type, std::filesystem::file_time_type> controls_stamp{};
    Uint32 controls_checked = 0;
    auto reload_stick_controls = [&](bool force) {
        if (!stick_as_buttons || (controls_global.empty() && controls_local.empty())) {
            return;
        }
        const Uint32 now = SDL_GetTicks();
        if (!force && now - controls_checked < 1000) {
            return;
        }
        controls_checked = now;
        std::error_code ignored;
        const auto stamp = std::make_pair(std::filesystem::last_write_time(controls_global, ignored),
                                          std::filesystem::last_write_time(controls_local, ignored));
        if (!force && stamp == controls_stamp) {
            return;
        }
        controls_stamp = stamp;
        rgds::ControlMapping mapping;
        mapping.load(controls_global, controls_local);
        stick_buttons.set_targets(mapping.stick);
    };
    reload_stick_controls(true);

    Canvas companion(lw, lh, lk);
    std::vector<TouchMark> touch_marks;
    const bool pointer_in_pixels = o.system == "flash" || o.system == "scummvm" || o.system == "easyrpg";
    Look look = session.look();
    // A game's art on the second screen in the palette the top screen shows it in.
    auto shade_look = [&]() {
        const int p = colour.palette();
        for (int i = 0; i < 4; ++i) {
            look.game_shades[i] =
                rgb_to_px(std::strcmp(session.core().system(), "gb") == 0 && p > 0 ? gb_palettes[p].shade[i]
                                                                                   : gb_palettes[0].shade[i]);
        }
    };
    shade_look();
    // The second screen's touches: under RG DS Core the bridge reads the
    // lower panel (Weston does not deliver it reliably) and sends them as
    // finger events with touchId -2; on its own the player reads it itself.
    // A finger at x, y of the lower panel (its 640x480 pixels) aims the light gun at the game pixel under it.
    auto aim = [&](int x, int y, bool down) {
        const SDL_Rect& d = lower.game_dest;
        const Picture game = session.core().picture();
        if (d.w <= 0 || d.h <= 0 || game.w <= 0 || game.h <= 0) {
            return;
        }
        const int wx = lower.area.x + x * lower.area.w / std::max(1, lw),
                  wy = lower.area.y + y * lower.area.h / std::max(1, lh);
        const bool inside = wx >= d.x && wy >= d.y && wx < d.x + d.w && wy < d.y + d.h;
        session.core().set_pointer(inside ? (wx - d.x) * game.w / d.w : -1, inside ? (wy - d.y) * game.h / d.h : -1,
                                   down);
    };
    // The same for the top panel's own touch screen: a game played by touch, left on the top screen (the second
    // screen keeping the keyboard or the touch pad), is still aimed at with a finger there.
    auto aim_top = [&](int x, int y, bool down) {
        const SDL_Rect& d = upper.game_dest;
        const Picture game = session.core().picture();
        if (d.w <= 0 || d.h <= 0 || game.w <= 0 || game.h <= 0) {
            return;
        }
        const int wx = upper.area.x + x * upper.area.w / std::max(1, lw),
                  wy = upper.area.y + y * upper.area.h / std::max(1, lh);
        const bool inside = wx >= d.x && wy >= d.y && wx < d.x + d.w && wy < d.y + d.h;
        session.core().set_pointer(inside ? (wx - d.x) * game.w / d.w : -1, inside ? (wy - d.y) * game.h / d.h : -1,
                                   down);
    };
    // The top panel's own touch screen (the Goodix on fe5c0000.i2c), for a game shown there and played by touch.
    rgds::TouchDevice top_touch;
    if ((session.companion() && session.companion()->top_is_touched()) || lightgun) {
        std::string device = std::getenv("RGDS_TOP_TOUCH_DEV") ? std::getenv("RGDS_TOP_TOUCH_DEV") : "";
        std::error_code error;
        if (device.empty()) {
            for (const auto& entry : std::filesystem::directory_iterator("/sys/class/input", error)) {
                const auto name = entry.path().filename().string();
                std::error_code resolve_error;
                if (name.rfind("event", 0) == 0 &&
                    std::filesystem::canonical(entry.path() / "device", resolve_error).string().find("fe5c0000") !=
                        std::string::npos) {
                    device = "/dev/input/" + name;
                }
            }
        }
        if (!device.empty()) {
            top_touch.open_device(device);
        }
    }
    // A pinch on the manual: every finger on the lower panel, read beside the bridge's one-finger stream (which
    // games and the rest of the second screen keep). Opened only for a game with a manual or a touch pad (a second
    // finger holds the mouse's button while the first slides); nothing is grabbed.
    rgds::TouchDevice pinch_touch;
    if (session.companion() && (session.companion()->has_manual() || session.companion()->wants_fingers())) {
        const char* lower_device = std::getenv("RGDS_TOUCH_DEV");
        if (lower_device && *lower_device && std::string(lower_device) != "none") {
            pinch_touch.open_device(lower_device);
            pinch_touch.hold_initial_contact();
        }
    }
    rgds::TouchDevice panel_touch;
    const bool panel_touch_open =
        !bridged && panel_touch.open_device(std::getenv("RGDS_TOUCH_DEV") ? std::getenv("RGDS_TOUCH_DEV") : "");
    const std::string brightness_file = o.data_root + "/second-screen.ini";
    if (session.companion()) {
        session.companion()->dock().set_brightness(read_brightness(brightness_file));
        session.companion()->dock().brightness_changed();
        session.companion()->dock().set_twelve_hour(look.twelve_hour);
    }
    Uint32 brightness_at = 0;
    uint64_t drawn_key = ~0ull;
    const double frame_seconds = 1.0 / session.frame_rate();
    const char* input_env = std::getenv("RGDS_PLAY_INPUT");
    const auto inputs = input_env ? read_inputs(input_env) : std::map<uint64_t, uint32_t>{};
    const char* shots_env = std::getenv("RGDS_PLAY_SHOTS");
    const std::string shots = shots_env ? shots_env : "";
    const char* every_env = std::getenv("RGDS_PLAY_SHOT_EVERY");
    const uint64_t shot_every = every_env ? uint64_t(std::max(1, std::atoi(every_env))) : 600;
    uint64_t next_shot = shot_every;
    const char* quit_env = std::getenv("RGDS_PLAY_QUIT_AT");
    const uint64_t quit_at = quit_env ? std::strtoull(quit_env, nullptr, 10) : 0;
    int logged_hud = 0;
    AchievementToast toast;
    Uint32 achievements_idle_at = 0;
    double owed = 0;
    bool fast = false;
    // While RG DS Core's menu is up (the runtime's ".blocked" beside the control file) the game holds still and
    // quiet, and the frames go on: on RG DS OS the bridge draws the menu into them (runtime/emulators.py).
    const char* control_env = std::getenv("RGDS_CONTROL_FILE");
    const std::string menu_block = bridged && control_env && *control_env ? std::string(control_env) + ".blocked" : "";
    bool held = false;
    Uint64 last = SDL_GetPerformanceCounter();
    Uint32 quit_held_since = 0;
    std::vector<int16_t> samples(4096 * 2);
    bool running = true;
    auto quit = [&](const char* why) {
        if (running) {
            std::fprintf(stderr, "rgds-play: quit: %s\n", why);
        }
        running = false;
    };
    while (running && !stop_requested) {
        if (wanted_park.exchange(-1) == 1) {
            // Parked behind Home: everything the game has is kept as it is, nothing is shown or heard.
            session.core().read_back_latest();
            keep_last_frame(session.core().picture()); // the launcher's "Where you left off" card
            session.flush();
            const bool flushed = session.core().flush_saves();
            if (audio) {
                SDL_ClearQueuedAudio(audio);
                SDL_PauseAudioDevice(audio, 1);
            }
            const bool had_pad = device_pad.active();
            device_pad.close();
            SDL_GL_MakeCurrent(upper.window, nullptr);
            SDL_SetHint("SDL_KMSDRM_PARK", "1");
            std::fprintf(stderr, "rgds-play: parked behind Home%s\n", flushed ? ", the game's saves written" : "");
            std::fflush(nullptr);
            if (int quiet = open("/dev/null", O_WRONLY | O_CLOEXEC); quiet >= 0) {
                dup2(quiet, STDOUT_FILENO);
                dup2(quiet, STDERR_FILENO);
                close(quiet);
            }
            park_state = 1;
            int want = -1;
            // The bridge hears the supervisor through its event hook: events are read (and dropped) until it asks.
            while (!stop_requested && want != 0) {
                for (SDL_Event e; SDL_PollEvent(&e);) {}
                want = wanted_park.exchange(-1);
                if (want != 0) {
                    SDL_Delay(20);
                }
            }
            if (stop_requested) {
                // Ended while parked (another game launched, a power off): the launcher has the panels; its saves
                // were written as it parked, so nothing of the display or the GPU is touched again.
                session.flush();
                std::fflush(nullptr);
                _exit(0);
            }
            std::string log;
            {
                std::lock_guard<std::mutex> guard(wanted_frame_lock);
                log.swap(wanted_park_log);
            }
            if (!log.empty()) {
                if (int out = open(log.c_str(), O_WRONLY | O_NONBLOCK | O_CLOEXEC); out >= 0) {
                    fcntl(out, F_SETFL, fcntl(out, F_GETFL) & ~O_NONBLOCK);
                    dup2(out, STDOUT_FILENO);
                    dup2(out, STDERR_FILENO);
                    close(out);
                }
            }
            SDL_SetHint("SDL_KMSDRM_PARK", "0");
            if (had_pad && device_pad.open()) {
                std::fprintf(stderr, "rgds-play: buttons from %s (grabbed)\n", device_pad.path().c_str());
            }
            // What was pressed while parked belonged to the launcher.
            SDL_PumpEvents();
            SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
            if (audio && !held) {
                SDL_PauseAudioDevice(audio, 0);
            }
            owed = 0;
            last = SDL_GetPerformanceCounter();
            drawn_key = ~0ull;
            park_state = 0;
            std::fprintf(stderr, "rgds-play: back from Home\n");
            continue;
        }
        int f = wanted_fit.exchange(-1), s = wanted_second.exchange(-1);
        std::string r;
        {
            std::lock_guard<std::mutex> guard(wanted_frame_lock);
            r.swap(wanted_frame);
        }
        if (f >= 0 || s >= 0 || !r.empty()) {
            if (f >= 0) {
                fit = f;
            }
            if (s >= 0) {
                // Only choosing the keyboard, or leaving it, moves the switch: a bezel or fit change sends the
                // unchanged second screen along and must leave what the owner flipped to alone.
                const bool now_keyboard = s == SecondKeyboard && !stereo_game;
                if (now_keyboard != keyboard_first && session.companion()) {
                    session.companion()->set_keyboard_first(now_keyboard, true);
                }
                keyboard_first = now_keyboard;
                stereo = s == SecondKeyboard && stereo_game;
                second = s == SecondKeyboard ? SecondCompanion : s;
                if (tall && second == SecondSwap) {
                    second = SecondCompanion;
                }
            }
            if (!r.empty() && r != frame.name) {
                frame = choose_frame(r, frames_folder, session.core().system());
            }
            drawn_key = ~0ull;
            std::fprintf(stderr, "rgds-play: game screen %s, second screen %s, frame %s\n", fit_name(fit),
                         stereo ? "3d" : second_name(second), frame.name.c_str());
        }
        if (int both = wanted_colours.exchange(-1); both >= 0) {
            const int pal = both / 16, col = both % 16;
            colour.set(session.core(), pal, col);
            if (session.companion()) {
                session.companion()->set_colour(colour);
            }
            shade_look();
            drawn_key = ~0ull;
            std::fprintf(stderr, "rgds-play: palette %s, colour %s\n", palette_slug(pal), correction_slug(col));
        }
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) {
                quit(bridged ? "the menu returned home" : "the window was closed");
            }
            if (e.type == SDL_KEYDOWN && !e.key.repeat) {
                const auto key = e.key.keysym.scancode;
                std::string why;
                if (key == SDL_SCANCODE_F5 && !state_slot.empty()) {
                    // The bridge waits for this file to change, then keeps it as the checkpoint. A tape still
                    // loading leaves nothing to resume: ".skip" tells it to keep the last one and go on.
                    bool ok = session.save_state_file(state_slot, why);
                    if (!ok && session.core().still_loading()) {
                        std::ofstream(state_slot + ".skip").put('\n');
                    }
                    std::fprintf(stderr, "rgds-play: state %s%s\n",
                                 ok ? "saved to " : "not saved: ", ok ? state_slot.c_str() : why.c_str());
                } else if (key == SDL_SCANCODE_F7 && !state_slot.empty()) {
                    bool ok = session.load_state_file(state_slot, why);
                    std::fprintf(stderr, "rgds-play: state %s%s\n",
                                 ok ? "loaded from " : "not loaded: ", ok ? state_slot.c_str() : why.c_str());
                    owed = 0;
                } else if (key == SDL_SCANCODE_TAB) {
                    fast = !fast;
                    std::fprintf(stderr, "rgds-play: fast-forward %s\n", fast ? "on" : "off");
                } else if (key == SDL_SCANCODE_ESCAPE && keyboard) {
                    quit("Escape");
                }
            }
            if (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == SDL_CONTROLLER_BUTTON_GUIDE && !bridged) {
                quit("Home");
            }
            if (e.type == SDL_CONTROLLERDEVICEADDED && !pad && !device_pad.active()) {
                pad = SDL_GameControllerOpen(e.cdevice.which);
            }
            // With the screens swapped a light-gun or mouse game is on the touch screen: a finger aims and fires, or
            // draws.
            if (lightgun && second == SecondSwap) {
                if (e.type == SDL_FINGERDOWN || e.type == SDL_FINGERMOTION || e.type == SDL_FINGERUP) {
                    int x = -1, y = -1;
                    if (e.tfinger.touchId == -2) {
                        x = int(e.tfinger.x * lw), y = int(e.tfinger.y * lh);
                    } else if (lower.window && e.tfinger.windowID == SDL_GetWindowID(lower.window)) {
                        int ww = 0, wh = 0;
                        SDL_GetWindowSize(lower.window, &ww, &wh);
                        x = (int(e.tfinger.x * ww) - lower.area.x) * lw / std::max(1, lower.area.w);
                        y = (int(e.tfinger.y * wh) - lower.area.y) * lh / std::max(1, lower.area.h);
                    }
                    aim(x, y, e.type != SDL_FINGERUP);
                } else if ((e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP) &&
                           e.button.which != SDL_TOUCH_MOUSEID && lower.window &&
                           e.button.windowID == SDL_GetWindowID(lower.window)) {
                    aim((e.button.x - lower.area.x) * lw / std::max(1, lower.area.w),
                        (e.button.y - lower.area.y) * lh / std::max(1, lower.area.h), e.type == SDL_MOUSEBUTTONDOWN);
                } else if (e.type == SDL_MOUSEMOTION && (e.motion.state & SDL_BUTTON_LMASK) &&
                           e.motion.which != SDL_TOUCH_MOUSEID && lower.window &&
                           e.motion.windowID == SDL_GetWindowID(lower.window)) {
                    // A desktop's mouse dragged: a finger drawing (Mario Paint).
                    aim((e.motion.x - lower.area.x) * lw / std::max(1, lower.area.w),
                        (e.motion.y - lower.area.y) * lh / std::max(1, lower.area.h), true);
                }
                // A desktop's mouse on the top panel: the second screen shown there (the top touch screen below).
                if ((e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP ||
                     (e.type == SDL_MOUSEMOTION && (e.motion.state & SDL_BUTTON_LMASK))) &&
                    e.button.which != SDL_TOUCH_MOUSEID && upper.window &&
                    e.button.windowID == SDL_GetWindowID(upper.window) && session.companion() && !stereo) {
                    const int mx = e.type == SDL_MOUSEMOTION ? e.motion.x : e.button.x,
                              my = e.type == SDL_MOUSEMOTION ? e.motion.y : e.button.y;
                    const SDL_Rect& a = upper.area;
                    if (mx >= a.x && my >= a.y && mx < a.x + a.w && my < a.y + a.h &&
                        session.touch(Touch{e.type == SDL_MOUSEBUTTONDOWN ? Touch::Down
                                            : e.type == SDL_MOUSEBUTTONUP ? Touch::Up
                                                                          : Touch::Move,
                                            (mx - a.x) * lw / std::max(1, a.w), (my - a.y) * lh / std::max(1, a.h)})) {
                        drawn_key = ~0ull;
                    }
                }
                continue;
            }
            if (lightgun && upper.window &&
                (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP ||
                 (e.type == SDL_MOUSEMOTION && (e.motion.state & SDL_BUTTON_LMASK))) &&
                e.button.which != SDL_TOUCH_MOUSEID && e.button.windowID == SDL_GetWindowID(upper.window)) {
                // A desktop's mouse on the top panel: the finger on the top touch screen, for a touch game left there.
                const int mx = e.type == SDL_MOUSEMOTION ? e.motion.x : e.button.x,
                          my = e.type == SDL_MOUSEMOTION ? e.motion.y : e.button.y;
                const SDL_Rect& a = upper.area;
                if (mx >= a.x && my >= a.y && mx < a.x + a.w && my < a.y + a.h) {
                    aim_top((mx - a.x) * lw / std::max(1, a.w), (my - a.y) * lh / std::max(1, a.h),
                            e.type != SDL_MOUSEBUTTONUP);
                    continue;
                }
            }
            // The second screen is the touch screen while it shows the companion or the info screen.
            if (!session.companion() || stereo || (second != SecondCompanion && second != SecondInfo)) {
                continue;
            }
            Touch t;
            bool have = false;
            if (e.type == SDL_FINGERDOWN || e.type == SDL_FINGERMOTION || e.type == SDL_FINGERUP) {
                t.kind = e.type == SDL_FINGERDOWN ? Touch::Down : e.type == SDL_FINGERUP ? Touch::Up : Touch::Move;
                if (e.tfinger.touchId == -2) { // the bridge's reader: the lower panel, in layout units
                    t.x = int(e.tfinger.x * lw);
                    t.y = int(e.tfinger.y * lh);
                    have = true;
                } else if (lower.window && e.tfinger.windowID == SDL_GetWindowID(lower.window)) {
                    int ww = 0, wh = 0;
                    SDL_GetWindowSize(lower.window, &ww, &wh);
                    t.x = (int(e.tfinger.x * ww) - lower.area.x) * lw / std::max(1, lower.area.w);
                    t.y = (int(e.tfinger.y * wh) - lower.area.y) * lh / std::max(1, lower.area.h);
                    have = true;
                }
            } else if ((e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP ||
                        (e.type == SDL_MOUSEMOTION && (e.motion.state & SDL_BUTTON_LMASK))) &&
                       e.button.which != SDL_TOUCH_MOUSEID && lower.window &&
                       e.button.windowID == SDL_GetWindowID(lower.window)) {
                // A desktop: the mouse stands in for a finger.
                const int mx = e.type == SDL_MOUSEMOTION ? e.motion.x : e.button.x,
                          my = e.type == SDL_MOUSEMOTION ? e.motion.y : e.button.y;
                t.kind = e.type == SDL_MOUSEBUTTONDOWN ? Touch::Down
                         : e.type == SDL_MOUSEBUTTONUP ? Touch::Up
                                                       : Touch::Move;
                t.x = (mx - lower.area.x) * lw / std::max(1, lower.area.w);
                t.y = (my - lower.area.y) * lh / std::max(1, lower.area.h);
                have = t.y >= 0 && t.y < lh;
            }
            if (have && session.touch(t)) {
                drawn_key = ~0ull;
            }
        }
        for (const auto& point : top_touch.poll()) {
            if (point.kind < 3 && lightgun && second != SecondSwap) {
                aim_top(point.x, point.y, point.kind != 2);
            }
            // The game on the touch screen below, the second screen (its keyboard, its touch pad) on the top one:
            // that is touched too.
            else if (point.kind < 3 && second == SecondSwap && session.companion() && !stereo) {
                if (session.touch(Touch{point.kind == 0   ? Touch::Down
                                        : point.kind == 1 ? Touch::Move
                                                          : Touch::Up,
                                        point.x, point.y})) {
                    drawn_key = ~0ull;
                }
            } else if (point.kind < 3 && session.companion()) {
                session.companion()->touch_top(Touch{point.kind == 0   ? Touch::Down
                                                     : point.kind == 1 ? Touch::Move
                                                                       : Touch::Up,
                                                     point.x, point.y});
            }
        }
        // ScummVM's Quit: home, as the player would ask for it.
        static bool quit_asked = false;
        if (session.core().finished() && !quit_asked) {
            quit_asked = true;
            if (!bridged || !ask_runtime(".home")) {
                quit("The game has quit");
            }
        }
        if (panel_touch_open && lightgun && second == SecondSwap) {
            for (const auto& point : panel_touch.poll()) {
                if (point.kind < 3) {
                    aim(point.x, point.y, point.kind != 2);
                }
            }
        }
        if (panel_touch_open && session.companion() && !stereo && (second == SecondCompanion || second == SecondInfo)) {
            for (const auto& point : panel_touch.poll()) {
                if (point.kind < 3) {
                    Touch t{point.kind == 0   ? Touch::Down
                            : point.kind == 1 ? Touch::Move
                                              : Touch::Up,
                            point.x, point.y};
                    if (session.touch(t)) {
                        drawn_key = ~0ull;
                    }
                }
            }
        }
        if (pinch_touch.available()) {
            pinch_touch.poll(); // its one finger is the bridge's too: only the whole set is used here
            std::vector<std::pair<int, int>> down;
            for (const auto& f : pinch_touch.fingers()) {
                down.emplace_back(f.x, f.y);
            }
            if (session.companion() && !stereo && second == SecondCompanion && !session.rewinding() &&
                session.companion()->fingers(down)) {
                drawn_key = ~0ull;
            }
        }
        uint32_t buttons = (keyboard ? keyboard_buttons(SDL_GetKeyboardState(nullptr)) : 0) | controller_buttons(pad);
        if (pad && stick_as_buttons) {
            reload_stick_controls(false);
            buttons |= stick_buttons.update(SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX),
                                            SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY),
                                            SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_RIGHTX),
                                            SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_RIGHTY));
        }
        if (device_pad.active()) {
            bool home = false;
            buttons |= device_pad.poll(home);
            if (home) {
                quit("Home");
            }
        }
        if (!bridged && (buttons & (Select | Start)) == (Select | Start)) {
            if (!quit_held_since) {
                quit_held_since = SDL_GetTicks();
            } else if (SDL_GetTicks() - quit_held_since > 1000) {
                quit("Select+Start held");
            }
        } else {
            quit_held_since = 0;
        }

        Uint64 now = SDL_GetPerformanceCounter();
        owed += double(now - last) / SDL_GetPerformanceFrequency() * (fast ? 3 : 1);
        last = now;
        // Keep the sound queue near its target by running a frame early or late.
        if (audio && !fast && pacing == 0) {
            Uint32 queued = SDL_GetQueuedAudioSize(audio);
            if (queued < target_queue / 2) {
                owed += frame_seconds * 0.05;
            } else if (queued > target_queue * 2) {
                owed -= frame_seconds * 0.05;
            }
        }
        // After a stall (a pause or a lid sleep stops the process), don't race.
        if (owed > frame_seconds * (fast ? 8 : 4)) {
            owed = frame_seconds;
        }
        // The Rewind screen holds the game the same way, and takes the pad.
        if (session.rewinding() && session.rewind_input(buttons, SDL_GetTicks(), look.animations)) {
            drawn_key = ~0ull;
        }
        if (const bool hold = (!menu_block.empty() && access(menu_block.c_str(), F_OK) == 0) || session.rewinding();
            hold != held) {
            held = hold;
            if (audio) {
                if (hold) {
                    SDL_ClearQueuedAudio(audio);
                }
                SDL_PauseAudioDevice(audio, hold ? 1 : 0);
            }
            std::fprintf(stderr, "rgds-play: %s\n",
                         !hold                 ? "playing again"
                         : session.rewinding() ? "held for rewind"
                                               : "held under the menu");
        }
        if (held) {
            owed = 0;
        }
        // RetroAchievements: answers from the site, and rcheevos kept awake while the menu holds the game.
        session.achievements().pump();
        if (held && SDL_GetTicks() - achievements_idle_at > 500) {
            achievements_idle_at = SDL_GetTicks();
            session.achievements().idle();
        }
        for (AchievementNotice n; session.achievements().take_notice(n);) {
            toast.add(std::move(n));
        }
        if (pad) {
            session.core().set_sticks(SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX),
                                      SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY),
                                      SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_RIGHTX),
                                      SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_RIGHTY));
        }
        session.core().set_fast_forward(fast);
        // PPSSPP keeps the game's time itself and a frame from it waits until the next is ready: holding it back here to
        // steer the sound queue only repeats a picture, one frame in twenty in OutRun 2006's 60 fps menus.
        if (core_paced && !held && !fast) {
            // The frame limit: one frame a pass relies on the present waiting for the panel's refresh, and when it
            // does not (the bridge's own present, a skipped picture that is never presented) PPSSPP ran as fast as
            // the handheld could. So a frame never starts before the game's own clock says it may: the refresh still
            // paces it when the present waits (a pass is then a whole frame), and the clock does when it does not.
            if (frame_limit) {
                const double frequency = double(SDL_GetPerformanceFrequency());
                const double clock = double(SDL_GetPerformanceCounter()) / frequency;
                // A pass that already took about a whole frame was timed by the refresh: follow the panel, not the
                // clock, or a panel a little faster than the game drifts ahead until a sleep misses a refresh.
                const bool refresh_paced = limit_mode != 2 && pass_at > 0 && clock - pass_at >= frame_seconds - 0.002;
                if (limit_at <= 0 || refresh_paced || clock - limit_at > frame_seconds * limit_debt) {
                    limit_at = clock; // the first frame, the refresh's pace, or the game fell behind: from now
                }
                // up to 2 ms early, so a pass the refresh already timed never sleeps past the next refresh
                if (const double wait = limit_at - clock - 0.002; wait > 0) {
                    timespec pause{0, long(std::min(wait, 0.25) * 1e9)};
                    nanosleep(&pause, nullptr);
                }
                pass_at = double(SDL_GetPerformanceCounter()) / frequency;
                limit_at += frame_seconds;
            }
            owed = frame_seconds;
        } else if (core_paced) {
            limit_at = pass_at = 0; // held or fast-forward: start again from the clock afterwards
        }
        while (owed >= frame_seconds) {
            uint32_t pressed = buttons;
            if (!inputs.empty()) {
                auto it = inputs.upper_bound(session.frames());
                pressed = it == inputs.begin() ? 0 : std::prev(it)->second;
            }
            // Off or the info screen: the game keeps its whole picture, HUD and all.
            if (session.companion()) {
                session.companion()->set_shown(!stereo && (second == SecondCompanion || second == SecondSwap));
            }
            session.frame(pressed);
            size_t heard = 0; // sound the frame made, in samples
            rumble(std::max(session.core().rumble(), session.companion() ? session.companion()->machine_click() : 0.f));
            owed -= frame_seconds;
            // A game can change its sound resolution (and so its rate) while it runs.
            if (stream && session.audio_rate() != stream_rate) {
                stream_rate = session.audio_rate();
                SDL_FreeAudioStream(stream);
                stream = SDL_NewAudioStream(AUDIO_S16SYS, 2, int(stream_rate), have.format, have.channels, have.freq);
                if (stretch) {
                    stretch.emplace(stream_rate);
                }
            }
            if (stream) {
                size_t n = session.audio(samples.data(), samples.size() / 2);
                heard = n;
                if (debug) {
                    for (size_t i = 0; i < n * 2; ++i) {
                        peak = std::max(peak, std::abs(int(samples[i])));
                    }
                }
                if (debug && session.frames() % 60 == 0) {
                    std::fprintf(stderr, "rgds-play: sound queue %u bytes, game %u Hz, peak %d, device %d, gaps %d\n",
                                 SDL_GetQueuedAudioSize(audio), stream_rate, peak, int(SDL_GetAudioDeviceStatus(audio)),
                                 gaps);
                    peak = 0;
                }
                // Nothing steers a self-paced game's queue, so what a stall leaves in it is dropped: sound on time.
                const Uint32 queued = audio ? SDL_GetQueuedAudioSize(audio) : 0;
                const bool too_late = pacing != 0 && queued > target_queue * (stretch ? 6 : 3);
                if (debug && queued == 0) {
                    ++gaps;
                    std::fprintf(stderr, "rgds-play: silence at frame %llu\n", (unsigned long long)session.frames());
                }
                if (stretch) {
                    const double at = double(SDL_GetPerformanceCounter()) / double(SDL_GetPerformanceFrequency());
                    if (fast || too_late) {
                        stretch->clear();
                    } else {
                        const double left =
                            double(queued) / (have.freq * have.channels * SDL_AUDIO_BITSIZE(have.format) / 8);
                        stretch->put(samples.data(), n);
                        stretched.clear();
                        stretch->take(sound_pace.speed(double(n) / stream_rate, at - sound_at, left), stretched);
                        if (!stretched.empty()) {
                            SDL_AudioStreamPut(stream, stretched.data(), int(stretched.size() * 2));
                        }
                    }
                    sound_at = at;
                } else if (n && !fast && !too_late) {
                    SDL_AudioStreamPut(stream, samples.data(), int(n * 4));
                }
                int ready;
                while ((ready = SDL_AudioStreamAvailable(stream)) > 0) {
                    std::vector<uint8_t> out(size_t(std::min(ready, 16384)));
                    int got = SDL_AudioStreamGet(stream, out.data(), int(out.size()));
                    if (got <= 0) {
                        break;
                    }
                    SDL_QueueAudio(audio, out.data(), Uint32(got));
                }
            } else {
                // No sound device or converter: the core's sound still has to go somewhere, or a libretro core's
                // buffer grows by ~11 MB a minute until the game runs out of memory.
                while (const size_t n = session.audio(samples.data(), samples.size() / 2)) {
                    heard += n;
                }
            }
            if (debug) {
                // The game's own speed: a self-paced core's sound is as long as the time it ran.
                const double at = double(SDL_GetPerformanceCounter()) / double(SDL_GetPerformanceFrequency());
                game_time += double(heard) / session.audio_rate();
                if (game_time_from <= 0 || at - game_time_from >= 5) {
                    if (game_time_from > 0) {
                        std::fprintf(stderr, "rgds-play: speed %.3f by the sound, %llu frames\n",
                                     game_time / (at - game_time_from), (unsigned long long)session.frames());
                    }
                    game_time = 0, game_time_from = at;
                }
            }
        }

        if (session.companion()) {
            // A line per change, so a log shows when the second screen took the HUD and gave it back.
            auto st = session.companion()->status();
            int hud = st.hud_split ? 2 : st.showing_hud ? 1 : 0;
            if (hud != logged_hud) {
                std::fprintf(stderr, "rgds-play: frame %llu, HUD %s (%s)\n", (unsigned long long)session.frames(),
                             hud == 2   ? "on the second screen"
                             : hud == 1 ? "kept, split off"
                                        : "on the game screen",
                             session.companion()->hud_probes(session.core()).c_str());
            }
            logged_hud = hud;
        }
        if (quit_at && session.frames() >= quit_at) {
            quit("RGDS_PLAY_QUIT_AT");
        }
        if (debug && session.frames() % 300 == 0 && upper.window != lower.window) {
            std::fprintf(stderr, "rgds-play: game window on display %d, second window on display %d\n",
                         SDL_GetWindowDisplayIndex(upper.window), SDL_GetWindowDisplayIndex(lower.window));
        }

        if (Companion* c = session.companion()) {
            Dock& dock = c->dock();
            c->set_time(SDL_GetTicks());
            c->set_info(second == SecondInfo);
            dock.set_reachable(second != SecondSwap);
            switch (dock.take_action()) {
            case Dock::Action::GameMenu:
                if (!bridged || !ask_runtime(".game-menu")) {
                    dock.report("Not available");
                }
                break;
            case Dock::Action::Rewind: {
                std::string why;
                if (session.open_rewind(why)) {
                    drawn_key = ~0ull;
                } else {
                    dock.report(why);
                }
                break;
            }
            case Dock::Action::Switcher:
                // On its own the player has no other games to switch to.
                if (!bridged || !ask_runtime(".menu")) {
                    dock.report("Not available");
                }
                break;
            case Dock::Action::Home:
                // The runtime saves first, as the menu's Return home does; on its own the player saves on quitting.
                if (!bridged || !ask_runtime(".home")) {
                    quit("Return home on the second screen");
                }
                break;
            case Dock::Action::None:
                break;
            }
            if (dock.brightness_changed()) {
                brightness_at = SDL_GetTicks() | 1;
            }
            if (brightness_at && SDL_GetTicks() - brightness_at > 800) {
                write_brightness(brightness_file, dock.brightness());
                brightness_at = 0;
            }
        }
        Panel& game_panel = second == SecondSwap ? lower : upper;
        // The touch pad's finger, lit over the second screen; and its mouse moving the pointer as far on the game's
        // screen as the finger goes on the pad, for the cores that count it in the picture's pixels (Flash, ScummVM).
        touch_marks.clear();
        if (session.companion() && !stereo && !session.rewinding()) {
            session.companion()->touch_marks(touch_marks);
            const Picture shown_game = session.core().picture();
            const SDL_Rect& d = game_panel.game_dest;
            if (pointer_in_pixels && d.w > 0 && d.h > 0 && shown_game.w > 0 && shown_game.h > 0) {
                session.companion()->set_pointer_scale(double(shown_game.w) * game_panel.area.w / (double(d.w) * lw),
                                                       double(shown_game.h) * game_panel.area.h / (double(d.h) * lh));
            }
        }
        bool companion_new = false;
        if (second != SecondOff && !stereo &&
            ((session.companion() || session.rewinding()) ? session.visual_key() != drawn_key : drawn_key != 0)) {
            session.render_companion(companion, look);
            drawn_key = session.visual_key();
            companion_new = true;
        }
        static SDL_Texture* gl_target = nullptr; // the texture the core was last told to draw into
        const bool one_window = lower.renderer == upper.renderer;
        const bool shooting = !shots.empty() && session.frames() >= next_shot;
        Canvas shot_top, shot_bottom;
        // PS2: a game that draws every third refresh leaves most passes with nothing new on either screen. Drawing and
        // presenting those anyway costs the GPU and waits for the panel. Never more than three in a row, so what the
        // runtime draws into the frames (its volume bar, a message) still shows at once.
        static uint64_t presented = 0;
        static int passed_over = 0;
        static bool marked = false;
        const uint64_t pictures = session.core().pictures();
        if (limit_mode == 2 && core_paced && pictures && pictures == presented && passed_over < 3 && !held && !fast &&
            !stereo && !shooting && !companion_new && !marked && touch_marks.empty() && !toast.busy()) {
            ++passed_over;
            continue;
        }
        presented = pictures;
        passed_over = 0;
        marked = !touch_marks.empty();
        // Each window in turn with its own context bound: cleared, drawn, read for a shot, presented.
        for (Panel* window : {&upper, &lower}) {
            if (window == &lower && one_window) {
                break;
            }
            use_panel(*window);
            SDL_SetRenderDrawColor(window->renderer, 0, 0, 0, 255);
            SDL_RenderClear(window->renderer);
            for (Panel* p : {&upper, &lower}) {
                if (p != window && !one_window) {
                    continue;
                }
                if (p == &game_panel) {
                    const Picture shown = colour.apply(session.game(shader_live() && !play_screen()));
                    const bool on_top = p == gpu_panel && gpu_core_shared; // the panel the core's context shares
                    const bool halves = tall && second == SecondCompanion;
                    draw_game(*p, shown, halves && fit == FitInteger ? FitSharp : fit, halves ? no_frame : frame,
                              session.font(),
                              on_top && session.core().drew_gl_target() && shown.w == p->game_w &&
                                  shown.h == p->game_h);
                    // The game's pointer, where it is now (Flash): drawn here, not into the game's picture.
                    if (int px = 0, py = 0; !session.rewinding() && session.core().pointer(px, py)) {
                        draw_game_pointer(p->renderer, p->marks, p->game_dest, shown.w, shown.h, px, py);
                    }
                    if (gpu_core_shared) {
                        if (on_top && p->game != gl_target) {
                            gl_target = p->game;
                            session.core().set_gl_target(gl_texture_name(p->game), p->game_w, p->game_h);
                        } else if (!on_top && gl_target) {
                            gl_target = nullptr;
                            session.core().set_gl_target(0, 0, 0);
                        }
                    }
                } else if (const Picture eye = stereo ? session.core().other_eye() : Picture{}; eye.px) {
                    draw_game(*p, eye, fit, frame, session.font()); // the right eye, as the left is drawn
                } else if (const Picture half = tall && second == SecondCompanion && !session.rewinding()
                                                    ? session.companion()->tall_lower()
                                                    : Picture{};
                           half.px) {
                    // A tall game's lower half drawn as the upper one is (same scale, filter and colours), so the
                    // two meet at the hinge as one screen; only the dock's button is taken from the second screen.
                    draw_game(*p, colour.apply(half), fit == FitInteger ? FitSharp : fit, no_frame, session.font());
                    if (companion_new) {
                        SDL_UpdateTexture(p->companion, nullptr, companion.data(), companion.pixel_w() * 4);
                    }
                    const Box b = session.companion()->tall_button(companion.w(), companion.h());
                    const float k = companion.scale();
                    const SDL_Rect from{int(b.x * k), int(b.y * k), int(b.w * k), int(b.h * k)},
                        to{p->area.x + b.x * p->area.w / companion.w(), p->area.y + b.y * p->area.h / companion.h(),
                           b.w * p->area.w / companion.w(), b.h * p->area.h / companion.h()};
                    SDL_RenderCopy(p->renderer, p->companion, &from, &to);
                } else if (second != SecondOff) {
                    if (companion_new) {
                        SDL_UpdateTexture(p->companion, nullptr, companion.data(), companion.pixel_w() * 4);
                    }
                    SDL_RenderCopy(p->renderer, p->companion, nullptr, &p->area);
                    draw_touch_marks(p->renderer, p->marks, p->area, touch_marks, look, lw, lh);
                }
                if (p == &lower && toast.busy()) {
                    toast.draw(p->renderer, p->area, look, session.font(), SDL_GetTicks());
                }
                if (shooting) {
                    read_panel(*p, p == &upper ? shot_top : shot_bottom);
                }
            }
            SDL_RenderPresent(window->renderer);
        }
        if (shooting) {
            write_bmp(shots + "/" + std::to_string(session.frames()) + ".bmp", shot_top, &shot_bottom);
            next_shot = session.frames() + shot_every - session.frames() % shot_every;
        }
    }
    if (stop_requested) {
        std::fprintf(stderr, "rgds-play: quit: asked to stop (signal)\n");
    } else {
        session.core().read_back_latest(); // PSP, N64, Dreamcast, Flash: their frames went straight to the panel
        keep_last_frame(session.core().picture());
    }
    device_pad.close();
    session.flush();
    std::fprintf(stderr, "rgds-play: saved, %llu frames\n", (unsigned long long)session.frames());
    // PPSSPP's teardown aborts or hangs when the game has only just started; everything is written by now.
    if (self_paced) {
        std::fflush(nullptr);
        _exit(0);
    }
    if (audio) {
        SDL_CloseAudioDevice(audio);
    }
    if (stream) {
        SDL_FreeAudioStream(stream);
    }
    if (pad) {
        SDL_GameControllerClose(pad);
    }
    close_gpu_core(); // while its context can still be made current
    if (gpu_core_context) {
        SDL_GL_DeleteContext(gpu_core_context);
    }
    for (Panel* p : {&upper, &lower}) {
        if (p->owns_window) {
            SDL_DestroyRenderer(p->renderer);
            SDL_DestroyWindow(p->window);
        }
    }
    SDL_Quit();
    return 0;
}
