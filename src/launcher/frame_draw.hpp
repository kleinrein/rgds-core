#pragma once
// Painting a frame: the bottom panel, view pushes and the top-level draw.
// Members of App in main.cpp; included once, right after the class.

void App::paint_bottom(SDL_Renderer* renderer, int y) {
    drawing_elements = true;
    element_origin_y = y;
    view_drawn_at = s.GetTicks();
    motion_hits.clear();
    bottom(renderer, y);
    drawing_elements = false;
}

// The lower panel: the page under an edge gesture follows the finger (or springs back), the page a gesture sent
// away flies off over the one it revealed, and otherwise the view transition paints the page.
void App::animated_bottom(SDL_Renderer* renderer, int y) {
    if (page_drag.active() && !gesture_canvas_failed && preferences.animations) {
        if (page_drag.holding() || page_drag.returning()) {
            draw_dragged_page(renderer, y);
            return;
        }
        // The page revealed under the departing card, as it is: the card is the whole transition. A Back slide
        // here as well showed the page that left a second time, sliding out under the card (owner, 2026-11-25).
        if (page_drag.departing()) {
            view_previous_ready = false;
            paint_bottom(renderer, y);
        } else {
            animated_page(renderer, y);
        }
        if (page_drag.departing() && gesture_canvas) {
            // The page that left, from where the finger had it.
            SDL_Rect clip{0, y, 640, 480};
            s.RenderSetClipRect(renderer, &clip);
            const int w = int(std::lround(640 * page_drag.scale)), h = int(std::lround(480 * page_drag.scale));
            SDL_Rect destination{int(std::lround(320 - w / 2.0 + page_drag.dx)),
                                 y + int(std::lround(240 - h / 2.0 + page_drag.dy)), w, h};
            s.SetTextureBlendMode(gesture_canvas, SDL_BLENDMODE_BLEND);
            s.SetTextureColorMod(gesture_canvas, 255, 255, 255);
            s.SetTextureAlphaMod(gesture_canvas, Uint8(std::lround(255 * std::clamp(page_drag.alpha, 0.0, 1.0))));
            s.RenderCopy(renderer, gesture_canvas, nullptr, &destination);
            s.SetTextureAlphaMod(gesture_canvas, 255);
            s.RenderSetClipRect(renderer, nullptr);
            gesture_frames++;
        }
        return;
    }
    animated_page(renderer, y);
}

// The live page drawn to its own canvas and shown where the gesture has it: lifted and smaller under a Home pull,
// pushed aside under a Back pull, with the panel's background behind.
void App::draw_dragged_page(SDL_Renderer* renderer, int y) {
    if (!gesture_canvas) {
        gesture_canvas = panel_canvas(renderer);
    }
    if (!gesture_canvas || s.SetRenderTarget(renderer, gesture_canvas) != 0) {
        s.ClearError();
        gesture_canvas_failed = true;
        page_drag.reset();
        paint_bottom(renderer, y);
        return;
    }
    s.RenderSetLogicalSize(renderer, 640, 480);
    s.RenderSetClipRect(renderer, nullptr);
    s.SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
    s.SetRenderDrawColor(renderer, 0, 0, 0, 0);
    s.RenderClear(renderer);
    s.SetRenderDrawBlendMode(renderer, o.game_menu ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
    view_motion.stop();
    paint_bottom(renderer, 0);
    s.RenderSetClipRect(renderer, nullptr);
    if (s.SetRenderTarget(renderer, nullptr) != 0) {
        throw std::runtime_error("Could not restore gesture canvas");
    }
    s.RenderSetLogicalSize(renderer, 640, o.preview ? 960 : 480);
    rect(renderer, 0, y, 640, 480, "background");
    SDL_Rect clip{0, y, 640, 480};
    s.RenderSetClipRect(renderer, &clip);
    const int w = int(std::lround(640 * page_drag.scale)), h = int(std::lround(480 * page_drag.scale));
    SDL_Rect destination{int(std::lround(320 - w / 2.0 + page_drag.dx)),
                         y + int(std::lround(240 - h / 2.0 + page_drag.dy)), w, h};
    if (page_drag.scale < .999) {
        // A soft shadow under the lifted page.
        const int spread = int(std::lround(14 * (1 - page_drag.scale) / .14));
        alpha_round(renderer, destination.x - spread / 2, destination.y + spread / 2, w + spread, h, 12,
                    shadow_colour(), std::clamp(int(std::lround(60 * (1 - page_drag.scale) / .14)), 0, 90));
    }
    s.SetTextureBlendMode(gesture_canvas, SDL_BLENDMODE_BLEND);
    s.SetTextureColorMod(gesture_canvas, 255, 255, 255);
    s.SetTextureAlphaMod(gesture_canvas, 255);
    s.RenderCopy(renderer, gesture_canvas, nullptr, &destination);
    s.RenderSetClipRect(renderer, nullptr);
    gesture_frames++;
}

// Retain the last displayed lower page. On a route change the incoming page is painted once,
// then both textures are composited until input or completion. No readback or input-time redraw.
void App::world_bottom(SDL_Renderer* renderer, int y) {
    const bool moving = view_motion.running && view_previous_ready;
    SDL_Texture*& target = moving ? view_canvas : view_previous;
    if (!moving || !world_destination_ready) {
        if (!target) {
            target = panel_canvas(renderer);
        }
        if (!target || s.SetRenderTarget(renderer, target) != 0) {
            s.ClearError();
            view_canvas_failed = true;
            clear_view_canvases();
            view_motion.stop();
            paint_bottom(renderer, y);
            return;
        }
        s.RenderSetLogicalSize(renderer, 640, 480);
        s.RenderSetClipRect(renderer, nullptr);
        const auto bg = theme.at("background");
        s.SetRenderDrawColor(renderer, bg.r, bg.g, bg.b, 255);
        s.RenderClear(renderer);
        paint_bottom(renderer, 0);
        s.RenderSetClipRect(renderer, nullptr);
        if (s.SetRenderTarget(renderer, nullptr) != 0) {
            throw std::runtime_error("Cannot restore world panel");
        }
        s.RenderSetLogicalSize(renderer, 640, o.preview ? 960 : 480);
        world_destination_ready = moving;
        view_previous_ready = true;
        if (!moving) {
            view_motion.stop();
        }
    }
    const SDL_Rect clip{0, y, 640, 480};
    s.RenderSetClipRect(renderer, &clip);
    s.SetTextureBlendMode(view_previous, SDL_BLENDMODE_NONE);
    s.SetTextureAlphaMod(view_previous, 255);
    s.RenderCopy(renderer, view_previous, nullptr, &clip);
    if (moving) {
        view_drawn_at = s.GetTicks();
        const auto pose = view_motion.pose(view_drawn_at);
        const double p = view_motion.world_progress(view_drawn_at);
        const SDL_Rect destination{int(std::lround(pose.x)), y + int(std::lround(pose.y)), 640, 480};
        s.SetTextureBlendMode(view_canvas, SDL_BLENDMODE_BLEND);
        // Narrow the period where two pages of text are visible together.
        const double opacity = ViewMotion::ease(std::min(1., p * 1.16));
        s.SetTextureAlphaMod(view_canvas, Uint8(std::lround(255 * opacity)));
        s.RenderCopy(renderer, view_canvas, nullptr, &destination);
        s.SetTextureAlphaMod(view_canvas, 255);
        ++view_animation_frames;
    }
    s.RenderSetClipRect(renderer, nullptr);
}

void App::animated_page(SDL_Renderer* renderer, int y) {
    if (view_motion_from_gesture) {
        // What is left of the motion once the card has gone: the page stays put, no slide or spring after it.
        if (view_motion.running) {
            view_previous_ready = false;
            paint_bottom(renderer, y);
            return;
        }
        view_motion_from_gesture = false;
    }
    if (view_transitions_enabled() && world_slide() && !view_canvas_failed) {
        world_bottom(renderer, y);
        return;
    }
    if (view_transitions_enabled() && layered(preferences.view_style) && !view_canvas_failed) {
        push_bottom(renderer, y);
        return;
    }
    if (!view_motion.running || view_canvas_failed) {
        paint_bottom(renderer, y);
        return;
    }
    if (!view_canvas) {
        view_canvas = panel_canvas(renderer);
    }
    if (!view_canvas || s.SetRenderTarget(renderer, view_canvas) != 0) {
        view_canvas_failed = true;
        view_motion.stop();
        s.ClearError();
        paint_bottom(renderer, y);
        return;
    }
    // SDL restores the window viewport/logical size when leaving a target.
    s.RenderSetLogicalSize(renderer, 640, 480);
    s.RenderSetClipRect(renderer, nullptr);
    paint_bottom(renderer, 0);
    s.RenderSetClipRect(renderer, nullptr);
    if (s.SetRenderTarget(renderer, nullptr) != 0) {
        throw std::runtime_error("Could not restore menu canvas");
    }
    s.RenderSetLogicalSize(renderer, 640, o.preview ? 960 : 480);
    rect(renderer, 0, y, 640, 480, "background");
    SDL_Rect clip{0, y, 640, 480};
    s.RenderSetClipRect(renderer, &clip);
    const auto pose = view_motion.pose(view_drawn_at);
    SDL_Rect destination{int(std::round(320 - 320 * pose.sx + pose.x)),
                         y + int(std::round(240 - 240 * pose.sy + pose.y)), int(std::round(640 * pose.sx)),
                         int(std::round(480 * pose.sy))};
    s.SetTextureBlendMode(view_canvas, SDL_BLENDMODE_BLEND);
    // One stable surface keeps text readable throughout the small spring.
    s.SetTextureColorMod(view_canvas, 255, 255, 255);
    s.SetTextureAlphaMod(view_canvas, 255);
    s.RenderCopyEx(renderer, view_canvas, nullptr, &destination, pose.tilt, nullptr, SDL_FLIP_NONE);
    s.RenderSetClipRect(renderer, nullptr);
    view_animation_frames++;
}

#include "launcher/signature_preview.hpp"

void App::draw_reveal(SDL_Renderer* renderer, SDL_Texture* front, int view_width, int view_height, SDL_Rect area,
                      const ViewMotion& motion, Uint32 now) {
    const bool themed = motion.style == ViewStyle::Theme;
    const bool horizontal = themed && motion.signature->horizontal;
    const bool back = motion.travel == ViewTravel::Back;
    const double p = motion.fade(now);
    const int intensity = int(std::lround(4 * p * (1 - p) * 255));
    s.SetTextureColorMod(front, 255, 255, 255);
    constexpr int step = ViewMotion::wave_strip;
    std::array<SDL_Rect, 2 * 640 / step> edge{};
    int count = 0;
    s.SetTextureBlendMode(front, SDL_BLENDMODE_NONE);
    s.SetTextureAlphaMod(front, 255);
    for (int i = 0; i < (horizontal ? 480 : 640); i += step) {
        ThemeMotion::Band band;
        if (themed) {
            band = motion.theme_band(i, now);
        } else {
            const int h = motion.wave_height(i, now);
            band = back ? ThemeMotion::Band{0, h} : ThemeMotion::Band{480 - h, 480};
        }
        const int size = band.last - band.first;
        if (!size) {
            continue;
        }
        auto strip = [&](int start, int length) {
            return horizontal ? SDL_Rect{start, i, length, step} : SDL_Rect{i, start, step, length};
        };
        auto dst = strip(band.first, size);
        const int x = dst.x * view_width / 640, top = dst.y * view_height / 480;
        const SDL_Rect src{x, top, (dst.x + dst.w) * view_width / 640 - x,
                           (dst.y + dst.h) * view_height / 480 - top};
        const int left = dst.x * area.w / 640, upper = dst.y * area.h / 480;
        dst = {area.x + left, area.y + upper, (dst.x + dst.w) * area.w / 640 - left,
               (dst.y + dst.h) * area.h / 480 - upper};
        if (dst.w > 0 && dst.h > 0) {
            s.RenderCopy(renderer, front, &src, &dst);
        }
        for (int boundary : {band.first, band.last}) {
            if (boundary > 0 && boundary < (horizontal ? 640 : 480)) {
                auto line = strip(boundary - 1, 2);
                line.x = area.x + line.x * area.w / 640;
                line.y = area.y + line.y * area.h / 480;
                line.w = horizontal ? 2 : step * area.w / 640;
                line.h = horizontal ? step * area.h / 480 : 2;
                edge[size_t(count++)] = line;
            }
        }
    }
    if (count && intensity) {
        const auto c = theme.at("accent");
        s.SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        s.SetRenderDrawColor(renderer, c.r, c.g, c.b, Uint8(intensity * 3 / 5));
        s.RenderFillRects(renderer, edge.data(), count);
    }
}

void App::push_bottom(SDL_Renderer* renderer, int y) {
    // Idle: straight to the panel. The capture that a transition needs
    // was taken when the input arrived (capture_view_for_input).
    if (!view_motion.running || !view_previous_ready) {
        view_previous_ready = false;
        paint_bottom(renderer, y);
        return;
    }
    if (!view_canvas) {
        view_canvas = panel_canvas(renderer, false, &view_width, &view_height);
    }
    auto fallback = [&]() {
        s.ClearError();
        clear_view_canvases();
        view_canvas_failed = true;
        view_motion.stop();
        paint_bottom(renderer, y);
    };
    if (!view_canvas || s.SetRenderTarget(renderer, view_canvas) != 0) {
        fallback();
        return;
    }
    s.RenderSetLogicalSize(renderer, 640, 480);
    s.RenderSetClipRect(renderer, nullptr);
    s.SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
    s.SetRenderDrawColor(renderer, 0, 0, 0, 0);
    s.RenderClear(renderer);
    s.SetRenderDrawBlendMode(renderer, o.game_menu ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
    paint_bottom(renderer, 0);
    if (s.SetRenderTarget(renderer, nullptr) != 0) {
        throw std::runtime_error("Could not restore push canvas");
    }
    s.RenderSetLogicalSize(renderer, 640, o.preview ? 960 : 480);
    SDL_Rect clip{0, y, 640, 480};
    s.RenderSetClipRect(renderer, &clip);
    rect(renderer, 0, y, 640, 480, "background");
    const auto layers = view_motion.push(view_drawn_at);
    auto layer = [&](SDL_Texture* texture, double x, double shade = 0, double alpha = 1, int dy = 0) {
        int light = int(std::round(255 * (1 - shade)));
        s.SetTextureColorMod(texture, light, light, light);
        s.SetTextureAlphaMod(texture, Uint8(std::lround(255 * alpha)));
        s.SetTextureBlendMode(texture, alpha < 1 ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
        SDL_Rect destination{int(std::round(x)), y + dy, 640, 480};
        s.RenderCopy(renderer, texture, nullptr, &destination);
        s.SetTextureColorMod(texture, 255, 255, 255);
        s.SetTextureAlphaMod(texture, 255);
    };
    const double p = view_motion.fade(view_drawn_at);
    const int intensity = int(std::lround(4 * p * (1 - p) * 255));
    auto shadow = [&](int edge, bool vertical) {
        s.SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        for (int i = 0; i < 8; ++i) {
            const int at = edge - 2 * (i + 1);
            blend_rect(renderer, vertical ? 0 : at, y + (vertical ? at : 0), vertical ? 640 : 2, vertical ? 2 : 480,
                       {0, 0, 0}, intensity * (8 - i) * (8 - i) / 200);
        }
    };
    if (view_motion.travel == ViewTravel::Fade) {
        layer(view_previous, 0);
        layer(view_canvas, 0, 0, p);
    } else if (view_motion.style == ViewStyle::Wave || view_motion.style == ViewStyle::Theme) {
        // On Back, shrink the outgoing mask to reverse the same reveal.
        const bool themed = view_motion.style == ViewStyle::Theme;
        const bool back = view_motion.travel == ViewTravel::Back;
        const bool reverse = themed && back;
        layer(reverse ? view_canvas : view_previous, 0, .09 * (reverse ? 1 - p : p));
        auto* front = reverse ? view_previous : view_canvas;
        draw_reveal(renderer, front, view_width, view_height, clip, view_motion, view_drawn_at);
    } else if (view_motion.style == ViewStyle::Lift) {
        const auto card = view_motion.lift(view_drawn_at);
        layer(card.above ? view_previous : view_canvas, 0, .22 * (card.above ? p : 1 - p), 1,
              card.above ? card.outgoing : card.incoming);
        const int edge = card.above ? card.incoming : card.outgoing;
        shadow(edge, true);
        layer(card.above ? view_canvas : view_previous, 0, 0, 1, edge);
    } else if (view_motion.style == ViewStyle::Zoom) {
        // Scaled about the panel centre; the outgoing view underneath.
        const auto zoom = view_motion.zoom(view_drawn_at);
        auto scaled = [&](SDL_Texture* texture, double scale, double alpha, double dx) {
            if (alpha <= .004) {
                return;
            }
            s.SetTextureAlphaMod(texture, Uint8(std::lround(255 * std::clamp(alpha, 0.0, 1.0))));
            s.SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
            const int w = int(std::lround(640 * scale)), h = int(std::lround(480 * scale));
            SDL_Rect destination{320 - w / 2 + int(std::lround(dx)), y + 240 - h / 2, w, h};
            s.RenderCopy(renderer, texture, nullptr, &destination);
            s.SetTextureAlphaMod(texture, 255);
        };
        scaled(view_previous, zoom.out_scale, zoom.out_alpha, zoom.out_dx);
        scaled(view_canvas, zoom.in_scale, zoom.in_alpha, zoom.in_dx);
    } else if (layers.incoming_above) {
        layer(view_previous, layers.outgoing, layers.shade);
        if (view_motion.travel == ViewTravel::Forward) {
            shadow(int(std::lround(layers.incoming)), false);
        }
        layer(view_canvas, layers.incoming, 0, layers.alpha);
    } else {
        layer(view_canvas, layers.incoming, layers.shade);
        shadow(int(std::lround(layers.outgoing)), false);
        layer(view_previous, layers.outgoing);
    }
    s.SetRenderDrawBlendMode(renderer, o.game_menu ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
    s.RenderSetClipRect(renderer, nullptr);
    view_animation_frames++;
    push_animation_frames++;
}

// The upper panel through a view transition: the same route, style and timing as the lower one. Idle frames cost one
// canvas copy; nothing is ever drawn twice for a transition that may not come.
void App::animated_top(SDL_Renderer* renderer, int y) {
    if (signature_picker() && !cc.shade.visible()) {
        top_previous_ready = top_fading = false;
        signature_top(renderer, y);
        return;
    }
    const bool enabled = view_transitions_enabled() && !view_canvas_failed && !top_canvas_failed && !embedded_menu &&
                         !o.port_menu && !probe && settings.page != Page::BootWarning &&
                         !(o.boot_startup && !library_ready);
    if (!enabled) {
        top_previous_ready = false;
        if (!(cc.shade.visible() && cc_veil() >= 255)) {
            top(renderer, y); // hidden under the Control Center's veil
        }
        return;
    }
    if (!top_canvas) {
        top_canvas = panel_canvas(renderer, true); // the upper panel: every frame goes through it, at panel size
    }
    // Under the Control Center the page holds still: the frame already on the panel is copied again instead of the
    // page being drawn into the panel-sized canvas every frame of a pull, and once the veil hides it, not even that
    // (the RG DS Plus, 2026-11-29).
    if (top_canvas && top_previous_ready && cc.shade.visible() && !view_motion.running) {
        if (cc_veil() < 255) {
            SDL_Rect clip{0, y, 640, 480};
            s.RenderSetClipRect(renderer, &clip);
            s.SetTextureBlendMode(top_previous, SDL_BLENDMODE_NONE);
            s.SetTextureColorMod(top_previous, 255, 255, 255);
            s.SetTextureAlphaMod(top_previous, 255);
            s.RenderCopy(renderer, top_previous, nullptr, &clip);
            s.RenderSetClipRect(renderer, nullptr);
        }
        return;
    }
    // A transition that interrupts another leaves from where the last one was heading, not from two pages ago.
    if (top_canvas && top_previous_ready && top_fading && view_motion.running && view_motion.started != top_fade_at) {
        std::swap(top_canvas, top_previous);
    }
    const bool reuse =
        world_slide() && top_fading && top_previous_ready && view_motion.running && top_fade_at == view_motion.started;
    if (!reuse) {
        if (!top_canvas || s.SetRenderTarget(renderer, top_canvas) != 0) {
            s.ClearError();
            top_canvas_failed = true;
            top_previous_ready = false;
            top(renderer, y);
            return;
        }
        s.RenderSetLogicalSize(renderer, 640, 480);
        s.RenderSetClipRect(renderer, nullptr);
        s.SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
        // The same background the panel itself is cleared to: a page that leaves it showing stays opaque in the fade.
        const auto background = theme.at("background");
        s.SetRenderDrawColor(renderer, background.r, background.g, background.b, o.game_menu ? 0 : 255);
        s.RenderClear(renderer);
        s.SetRenderDrawBlendMode(renderer, o.game_menu ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
        top(renderer, 0);
        s.RenderSetClipRect(renderer, nullptr);
        if (s.SetRenderTarget(renderer, nullptr) != 0) {
            throw std::runtime_error("Could not restore upper canvas");
        }
        s.RenderSetLogicalSize(renderer, 640, o.preview ? 960 : 480);
    }
    rect(renderer, 0, y, 640, 480, "background");
    SDL_Rect clip{0, y, 640, 480};
    s.RenderSetClipRect(renderer, &clip);
    auto show = [&](SDL_Texture* texture, const SDL_Rect& destination, double alpha = 1, double shade = 0) {
        const int light = int(std::lround(255 * (1 - shade)));
        s.SetTextureBlendMode(texture, alpha < 1 ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
        s.SetTextureColorMod(texture, light, light, light);
        s.SetTextureAlphaMod(texture, Uint8(std::lround(255 * std::clamp(alpha, 0.0, 1.0))));
        s.RenderCopy(renderer, texture, nullptr, &destination);
        s.SetTextureColorMod(texture, 255, 255, 255);
        s.SetTextureAlphaMod(texture, 255);
    };
    // The upper screen keeps to a plain crossfade whatever the lower screen does: the panel is text and a clock,
    // and moving or scaling the slab glitched on the handheld (two device trials on 2026-11-01).
    const bool travelling = view_motion.running && top_previous_ready;
    if (!travelling) {
        top_fading = false;
        show(top_canvas, SDL_Rect{0, y, 640, 480});
        // The frame on the panel is the one a coming transition leaves from.
        std::swap(top_canvas, top_previous);
        top_previous_ready = true;
        s.RenderSetClipRect(renderer, nullptr);
        return;
    }
    // Its own clock: this panel is drawn before the lower one stamps view_drawn_at, which on a transition's first
    // frame is still older than its start.
    const double p = view_motion.fade(s.GetTicks());
    if (top_fading && top_fade_at == view_motion.started && p < top_fade_seen) {
        top_fade_reversals++;
    }
    top_fading = true;
    top_fade_at = view_motion.started;
    top_fade_seen = p;
    show(top_previous, SDL_Rect{0, y, 640, 480});
    if (p > .004) {
        show(top_canvas, SDL_Rect{0, y, 640, 480}, std::min(p, .999));
    }
    s.RenderSetClipRect(renderer, nullptr);
    top_animation_frames++;
}

void App::draw(bool screenshot) {
    rewind_tidy();
    if (picker_was_open && !picker_open) {
        picker_closed_at = s.GetTicks();
        // Measured only while the Storage sheet is up.
        if (picker_storage && worker > 0 && worker_action == "device.storage") {
            stop_worker();
        }
    }
    picker_was_open = picker_open;
    if (filter_was_open && !filter_sheet_open) {
        filter_closed_at = s.GetTicks();
    }
    filter_was_open = filter_sheet_open;
    const auto frame_now = s.GetTicks();
    breeze_frame = frame_now; // Both panels sample the same position, even on separate renderers.
    if (revealing) {
        reveal_age = frame_now - reveal_at;
        revealing = reveal_age < reveal_ms && world_visible() && preferences.animations && !launching &&
                    settings.page != Page::PinPad && !cc.shade.visible();
        // Invalidate the first clean frame too, so the last glints never remain on an idle upper panel.
        top_seen.clear();
        if (revealing) {
            ++reveal_frames;
        }
    }
    sync_view_motion(frame_now);
    const auto reads =
                   library_cache.counters.file_reads + media.counters.file_reads + shader_preview.counters.file_reads,
               checks = library_cache.counters.stamp_checks + media.counters.stamp_checks +
                        shader_preview.counters.stamp_checks;
    auto begin_panel = [&](SDL_Renderer* renderer) {
        // A swapped back buffer has undefined contents. Clear the complete
        // target, independently of the previous page's clip/blend state.
        if (s.RenderSetClipRect(renderer, nullptr) != 0 ||
            s.SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE) != 0) {
            throw std::runtime_error(std::string("Panel state: ") + s.GetError());
        }
        const auto background = theme.at("background");
        // A game menu is drawn over the game; the port helper on RG DS OS has a panel of its own and is opaque.
        const bool transparent = o.game_menu && !port_lease && !game_keyboard();
        s.SetRenderDrawColor(renderer, background.r, background.g, background.b, transparent ? 0 : 255);
        if (s.RenderClear(renderer) != 0) {
            throw std::runtime_error(std::string("Panel clear: ") + s.GetError());
        }
        s.SetRenderDrawBlendMode(renderer, o.game_menu ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
    };
    auto flush_panel = [&](SDL_Renderer* renderer) {
        if (s.RenderFlush(renderer) != 0) {
            throw std::runtime_error(std::string("Panel draw: ") + s.GetError());
        }
    };
    auto present_panel = [&](SDL_Renderer* renderer) {
        s.ClearError();
        s.RenderPresent(renderer);
        if (const char* error = s.GetError(); error && *error) {
            throw std::runtime_error(std::string("Panel presentation: ") + error);
        }
    };
    if (o.preview) {
        zoom_render(surfaces[0].renderer, 480, true);
        systems_grid_render(surfaces[0].renderer, 480, true);
        cc_prepare(surfaces[0].renderer);
        begin_panel(surfaces[0].renderer);
        animated_top(surfaces[0].renderer, 0);
        cc_draw_top(surfaces[0].renderer, 0);
        if (!cc_covers()) {
            cc_page_under(surfaces[0].renderer, 480);
        }
        cc_draw_bottom(surfaces[0].renderer, 480);
        if (revealing) {
            reveal_panel(surfaces[0].renderer, 0, false);
            reveal_panel(surfaces[0].renderer, 480, true);
        }
        touch_feedback(surfaces[0].renderer, 480);
        draw_toasts(surfaces[0].renderer, 480);
        loading_overlay(surfaces[0].renderer, 0, false);
        loading_overlay(surfaces[0].renderer, 480, true);
        shutdown_overlay(surfaces[0].renderer, 0, true);
        shutdown_overlay(surfaces[0].renderer, 480, false);
        if (!embedded_menu) {
            volume_feedback(surfaces[0].renderer, 0);
        }
        if (!screenshot) {
            shutter_overlay(surfaces[0].renderer);
        }
        flush_panel(surfaces[0].renderer);
        if (screenshot) {
            save(surfaces[0].renderer, o.screenshot);
        }
        present_panel(surfaces[0].renderer);
    } else {
        // SDL GLES2 readback/present relies on the current GL context when
        // batching is disabled. Finish each panel before drawing the next
        // so the upper window is never read or swapped with the lower
        // renderer's context still current.
        for (int i = 0; i < 2; i++) {
            auto* renderer = surfaces[i].renderer;
            if (i == 0 && !screenshot && chat_open && (chat.drawing || chat.view == pictochat::View::Lobby) &&
                !view_motion.running && !cc.shade.visible() && chat_top_signature() == chat_top_seen) {
                continue;
            }
            // The lower panel is presented every frame even when the music player's page is still: on the handheld a
            // panel presented only now and then showed an old frame when a view transition (B back to Home) started
            // presenting it at full rate again (2026-11-12).
            if (i == 0 && !screenshot && !shutter_active() && settings.page != Page::Photo &&
                settings.page != Page::Rewind) {
                const auto signature = top_signature(s.GetTicks());
                if (!signature.empty() && signature == top_seen) {
                    top_skips++;
                    continue;
                }
                top_seen = signature;
                top_drawn_at = s.GetTicks();
            }
            ui_trace.mark(i == 0 ? UiTrace::TopDraw : UiTrace::BottomDraw, rendered_frames, uint32_t(settings.page));
            const double drawn_from = frame_log.file ? FrameLog::clock() : 0;
            if (i == 0) {
                frame_log.top_frames++;
            } else if (!embedded_menu) { // the walls' new tiles, before the frame
                zoom_render(renderer, 0, true);
                systems_grid_render(renderer, 0, true);
                cc_prepare(renderer);
            }
            begin_panel(renderer);
            if (i == 0) {
                animated_top(renderer, 0);
                cc_draw_top(renderer, 0);
                if (revealing) {
                    reveal_panel(renderer, 0, false);
                }
            } else {
                if (!cc_covers()) {
                    cc_page_under(renderer, 0); // under the whole shade the page need not be drawn
                }
                cc_draw_bottom(renderer, 0);
                if (revealing) {
                    reveal_panel(renderer, 0, true);
                }
                touch_feedback(renderer, 0);
                draw_toasts(renderer, 0);
            }
            loading_overlay(renderer, 0, i == 1);
            shutdown_overlay(renderer, 0, i == 0);
            if (i == 0 && !embedded_menu) {
                volume_feedback(renderer, 0);
            }
            if (!screenshot) {
                shutter_overlay(renderer);
            }
            ui_trace.mark(i == 0 ? UiTrace::TopFlush : UiTrace::BottomFlush, rendered_frames, uint32_t(settings.page));
            flush_panel(renderer);
            const double flushed = frame_log.file ? FrameLog::clock() : 0;
            if (frame_log.file) {
                frame_log.add(i == 0 ? FrameLog::TopDraw : FrameLog::BottomDraw, flushed - drawn_from);
            }
            if (screenshot) {
                save(renderer, o.screenshot.string() + (i == 0 ? "-top.bmp" : "-bottom.bmp"));
            }
            if (!embedded_menu && surfaces[i].window) { // the port helper's top canvas on RG DS OS has no window
                ui_trace.mark(i == 0 ? UiTrace::TopPresent : UiTrace::BottomPresent, rendered_frames,
                              uint32_t(settings.page));
                present_panel(renderer);
                if (frame_log.file) {
                    frame_log.add(i == 0 ? FrameLog::TopPresent : FrameLog::BottomPresent, FrameLog::clock() - flushed);
                }
            }
        }
        if (embedded_menu) {
            // Keep the shared sequence stable during software rendering. Copy both panels
            // even if the top was cached, since the shared frame alternates slots.
            auto* pixels = overlay.begin();
            for (int i = 0; i < 2; ++i) {
                const double start = frame_log.file ? FrameLog::clock() : 0;
                const auto* bitmap = surfaces[i].bitmap;
                auto* dst = pixels + i * overlay_panel_bytes;
                if (bitmap->pitch == 640 * 4) {
                    std::memcpy(dst, bitmap->pixels, overlay_panel_bytes);
                } else {
                    for (int row = 0; row < 480; ++row) {
                        std::memcpy(dst + row * 2560, static_cast<const Uint8*>(bitmap->pixels) + row * bitmap->pitch,
                                    2560);
                    }
                }
                if (frame_log.file) {
                    frame_log.add(i == 0 ? FrameLog::TopPresent : FrameLog::BottomPresent, FrameLog::clock() - start);
                }
            }
            overlay.publish();
        }
    }
    rendered_frames++;
    render_file_reads +=
        library_cache.counters.file_reads + media.counters.file_reads + shader_preview.counters.file_reads - reads;
    render_stamp_checks += library_cache.counters.stamp_checks + media.counters.stamp_checks +
                           shader_preview.counters.stamp_checks - checks;
    ui_trace.mark(UiTrace::FrameDone, rendered_frames, uint32_t(settings.page));
    update_health(true);
    if (rendered_frames == 1) {
        launch_profile.finish(o.game_menu);
    }
    if (rendered_frames == 1 && o.game_menu && !embedded_menu && !o.preview) {
        if (const char* ready = std::getenv("RGDS_MENU_READY_FILE")) {
            auto pending = std::string(ready) + ".pending";
            std::ofstream file(pending);
            file << getpid() << '\n';
            file.close();
            if (file) {
                std::error_code ec;
                fs::rename(pending, ready, ec);
            }
        }
    }
    if (o.boot_ready_fd >= 0) {
        const char ready = '1';
        int flags = 0;
#ifdef MSG_NOSIGNAL
        flags = MSG_NOSIGNAL;
#elif defined(SO_NOSIGPIPE)
        const int suppress = 1;
        setsockopt(o.boot_ready_fd, SOL_SOCKET, SO_NOSIGPIPE, &suppress, sizeof(suppress));
#endif
        // The guardian may have exited. A failed notification never interrupts
        // presentation, and the nonblocking socket cannot delay the first frame.
        send(o.boot_ready_fd, &ready, 1, flags);
        ::close(o.boot_ready_fd);
        o.boot_ready_fd = -1;
    }
    if (settings.page == Page::BootWarning && !boot_displayed) {
        boot_displayed = true;
        boot_displayed_at = s.GetTicks();
    }
    dirty = false;
}
