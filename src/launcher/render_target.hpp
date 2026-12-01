#pragma once
// Two GL renderers (one per panel on the handheld) and SDL 2.32's render targets: GLES2_SetRenderTarget binds the
// framebuffer in whichever GL context is current, and SDL_SetRenderTarget only makes its own renderer's context
// current when it has queued draws to flush first (FlushRenderCommands returns early on an empty queue). A target
// switched on the lower renderer right after the upper one presented went into the upper panel's context: the upper
// panel then drew into a texture and kept showing old frames, flickering between them, and the lower one drew
// through a target's projection, upside down (RG DS Plus, 2026-12-01: a pull of the Control Center draws its page
// canvas in the middle of the frame; Select finds it drawn ahead). Binding one of the renderer's own textures through
// SDL_GL_BindTexture makes its context current before the switch.
#include "platform/sdl_dynamic.hpp"

#include <cstring>

namespace rgds::render_target {
inline Sdl* api = nullptr;
inline decltype(&SDL_SetRenderTarget) set = nullptr;
inline long activations = 0;

inline void own_context(SDL_Renderer* renderer, SDL_Texture* texture) {
    if (!texture) {
        return;
    }
    SDL_RendererInfo info{};
    if (api->GetRendererInfo(renderer, &info) != 0 || !info.name || std::strncmp(info.name, "opengl", 6) != 0) {
        return;
    }
    if (api->GL_BindTexture(texture, nullptr, nullptr) == 0) {
        api->GL_UnbindTexture(texture);
        activations++;
    }
}

// Every SetRenderTarget through `s` from now on runs in its renderer's own context.
inline void install(Sdl& s) {
    if (api) {
        return;
    }
    api = &s;
    set = s.SetRenderTarget;
    s.SetRenderTarget = [](SDL_Renderer* r, SDL_Texture* t) {
        // The new target or the one being left: SDL returns early when they are the same.
        own_context(r, t ? t : api->GetRenderTarget(r));
        return set(r, t);
    };
}
} // namespace rgds::render_target
