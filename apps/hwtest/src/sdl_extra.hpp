// SPDX-License-Identifier: GPL-3.0-or-later
// What Hardware test needs from SDL beyond the kit: whether a pad is there, and its name. Everything else comes from
// the kit since 2026-12-01 (every button and both sticks, each panel's fingers with their time stamps, the system's
// keys through the raw event hook). The kit loads SDL at run time and keeps it to itself
// (sdk/appkit/src/appkit.cpp), so the same library is opened here again (dlopen hands back the one already loaded)
// and the extra calls are looked up in it. Only SDL 2.0.10 APIs; any call that is missing turns just its feature off.
#pragma once
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <dlfcn.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace hw {

// clang-format off
#define HW_SDL(X) \
 X(GetError) X(NumJoysticks) X(IsGameController) X(GameControllerOpen) \
 X(GameControllerGetAttached) X(GameControllerGetButton) X(GameControllerGetAxis) X(GameControllerName)
// clang-format on

struct Sdl {
    void* handle = nullptr;
#define HW_DECLARE(name) decltype(&SDL_##name) name = nullptr;
    HW_SDL(HW_DECLARE)
#undef HW_DECLARE

    bool load() {
        if (handle) {
            return true;
        }
        // The kit's own search order, so the first that opens is the library the kit already holds.
        const char* candidates[] = {
            std::getenv("RGDS_SDL_LIBRARY"), "libSDL2-2.0.so.0", "libSDL2.so", "/opt/homebrew/lib/libSDL2.dylib",
            "/usr/local/lib/libSDL2.dylib",  "libSDL2.dylib"};
        for (auto path : candidates) {
            if (path && *path && (handle = dlopen(path, RTLD_NOW | RTLD_LOCAL))) {
                break;
            }
        }
        if (!handle) {
            return false;
        }
#define HW_LOAD(name) name = reinterpret_cast<decltype(name)>(dlsym(handle, "SDL_" #name));
        HW_SDL(HW_LOAD)
#undef HW_LOAD
        return true;
    }

    std::string error() const { return GetError ? GetError() : "SDL is not loaded"; }

    bool pad_calls() const { return NumJoysticks && IsGameController && GameControllerOpen && GameControllerGetButton; }
};

// ---------------------------------------------------------------------------------------------------------------
// The pad, read directly: every button SDL's mapping names and the stick's axes.

struct Pad {
    SDL_GameController* controller = nullptr;
    std::string name;

    void find(Sdl& sdl) {
        if (!sdl.pad_calls()) {
            return;
        }
        if (controller && sdl.GameControllerGetAttached && sdl.GameControllerGetAttached(controller)) {
            return;
        }
        controller = nullptr;
        for (int i = 0; i < sdl.NumJoysticks(); i++) {
            if (sdl.IsGameController(i) && (controller = sdl.GameControllerOpen(i))) {
                const char* n = sdl.GameControllerName ? sdl.GameControllerName(controller) : nullptr;
                name = n ? n : "";
                break;
            }
        }
    }

    bool button(Sdl& sdl, SDL_GameControllerButton b) const {
        return controller && sdl.GameControllerGetButton(controller, b) != 0;
    }

    double axis(Sdl& sdl, SDL_GameControllerAxis a) const {
        if (!controller || !sdl.GameControllerGetAxis) {
            return 0;
        }
        return std::max(-1.0, sdl.GameControllerGetAxis(controller, a) / 32767.0);
    }
};

} // namespace hw
