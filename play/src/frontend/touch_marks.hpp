// SPDX-License-Identifier: GPL-3.0-or-later
// The touch pad's finger lit on the second screen (companion/view.hpp TouchMark): a soft glow and a thin ring drawn as
// textured quads over the companion's canvas every frame, so following a finger never redraws or uploads the canvas.
#pragma once
#include "companion/view.hpp"
#include "ui/look.hpp"

#include <SDL2/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace play {

// Made on a renderer's first use (a texture belongs to its renderer).
struct TouchMarkTextures {
    SDL_Texture* glow = nullptr;
    SDL_Texture* ring = nullptr;
    SDL_Texture* arrow = nullptr;
};

// The game's pointer drawn by the player over the picture (Core::pointer, Flash): the core's own arrow (ARROW in
// play/ruffle/src/lib.rs, X the rim, o the inside) at 2 picture pixels a dot, put where the pointer is as the panel
// is drawn. Moving it costs one small quad, never the game's picture sent again.
inline void draw_game_pointer(SDL_Renderer* renderer, TouchMarkTextures& textures, const SDL_Rect& dest, int picture_w,
                              int picture_h, int x, int y) {
    static constexpr const char* arrow[] = {"X.........", "XX........", "XoX.......", "XooX......",
                                            "XoooX.....", "XooooX....", "XoooooX...", "XooooooX..",
                                            "XoooXXXXX.", "XooX......", "XoX.......", "XX........"};
    constexpr int aw = 10, ah = 12, dot = 2;
    if (picture_w <= 0 || picture_h <= 0 || dest.w <= 0 || dest.h <= 0) {
        return;
    }
    if (!textures.arrow) {
        uint32_t px[aw * ah];
        for (int r = 0; r < ah; ++r) {
            for (int c = 0; c < aw; ++c) {
                px[r * aw + c] = arrow[r][c] == 'X' ? 0xFF202020u : arrow[r][c] == 'o' ? 0xFFFFFFFFu : 0;
            }
        }
        textures.arrow = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, aw, ah);
        if (!textures.arrow) {
            return;
        }
        SDL_UpdateTexture(textures.arrow, nullptr, px, aw * 4);
        SDL_SetTextureBlendMode(textures.arrow, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(textures.arrow, SDL_ScaleModeNearest);
    }
    const float kx = float(dest.w) / float(picture_w), ky = float(dest.h) / float(picture_h);
    const SDL_FRect to{dest.x + x * kx, dest.y + y * ky, aw * dot * kx, ah * dot * ky};
    SDL_Rect clip_was;
    const bool clipped = SDL_RenderIsClipEnabled(renderer);
    SDL_RenderGetClipRect(renderer, &clip_was);
    SDL_RenderSetClipRect(renderer, &dest); // inside the picture, as the core drew it
    SDL_RenderCopyF(renderer, textures.arrow, nullptr, &to);
    SDL_RenderSetClipRect(renderer, clipped ? &clip_was : nullptr);
}

// One of the touch marks' two shapes as a white texture with its coverage in alpha: a soft disc (its glow falling off
// smoothly to nothing at the edge) or a ring a twelfth of its radius thick, its edges anti-aliased.
inline SDL_Texture* mark_texture(SDL_Renderer* renderer, bool ring) {
    constexpr int n = 128;
    std::vector<uint32_t> px(n * n);
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            const float dx = (x + 0.5f) / (n / 2.f) - 1, dy = (y + 0.5f) / (n / 2.f) - 1;
            const float r = std::sqrt(dx * dx + dy * dy);
            float a;
            if (ring) {
                const float half = 1 / 24.f, edge = 2.f / n;
                a = std::clamp((half - std::abs(r - (1 - half - edge))) / edge + 0.5f, 0.f, 1.f);
            } else {
                const float f = std::clamp(1 - r, 0.f, 1.f);
                a = f * f * (3 - 2 * f); // smoothstep: full in the middle, nothing at the rim
            }
            px[y * n + x] = 0x00FFFFFFu | (uint32_t(std::lround(a * 255)) << 24);
        }
    }
    SDL_Texture* t = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, n, n);
    if (!t) {
        return nullptr;
    }
    SDL_UpdateTexture(t, nullptr, px.data(), n * 4);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(t, SDL_ScaleModeLinear);
    return t;
}

// The second screen's touch marks (companion/view.hpp TouchMark) over its canvas: glows in the accent colour, rings
// in the ink colour, each a quad from the layout's 640x480 into the panel's area.
inline void draw_touch_marks(SDL_Renderer* renderer, TouchMarkTextures& textures, const SDL_Rect& area,
                             const std::vector<TouchMark>& marks, const Look& look, int lw, int lh) {
    if (marks.empty()) {
        return;
    }
    if (!textures.glow) {
        textures.glow = mark_texture(renderer, false);
    }
    if (!textures.ring) {
        textures.ring = mark_texture(renderer, true);
    }
    const float kx = float(area.w) / float(lw), ky = float(area.h) / float(lh);
    for (const TouchMark& m : marks) {
        SDL_Texture* t = m.kind == TouchMark::Ring ? textures.ring : textures.glow;
        if (!t || m.alpha <= 0 || m.radius <= 0) {
            continue;
        }
        const Rgb c = m.kind == TouchMark::Ring ? look.ink : look.accent;
        SDL_SetTextureColorMod(t, c.r, c.g, c.b);
        SDL_SetTextureAlphaMod(t, Uint8(std::lround(std::clamp(m.alpha, 0.f, 1.f) * 255)));
        const SDL_FRect to{area.x + (m.x - m.radius) * kx, area.y + (m.y - m.radius) * ky, 2 * m.radius * kx,
                           2 * m.radius * ky};
        SDL_RenderCopyF(renderer, t, nullptr, &to);
    }
}

} // namespace play
