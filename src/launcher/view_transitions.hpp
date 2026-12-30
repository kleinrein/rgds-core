#pragma once
// View transitions: the slide/zoom motion between pages and the input captured while it runs.
// Members of App in main.cpp; included once, right after the class.

void App::motion_input(int code) {
    view_route = (code == 3 || (code == 7 && settings.page != Page::Library) ||
                  (code == 2 && settings.page == Page::Display) || (code == 4 && settings.page == Page::Keyboard))
                     ? ViewTravel::Back
                 : code == 0 ? ViewTravel::Left
                 : code == 1 ? ViewTravel::Right
                             : ViewTravel::Forward;
    if (world_visible() && view_motion.running && view_motion.world_duration) {
        // The very next command acts on the destination, including Back during entry.
        if (world_destination_ready) {
            std::swap(view_canvas, view_previous);
        }
        world_destination_ready = false;
        view_motion.stop();
    }
    if (view_transitions_enabled() && !world_visible() && preferences.view_style == ViewStyle::Spring) {
        view_motion.interact(s.GetTicks(), motion_touch ? contact_x : 320, motion_touch ? contact_y : 240);
    }
}

void App::move_element(uint32_t id, int& x, int& y, int width, int height, bool focused, int clip_top, int clip_bottom,
                       int clip_left, int clip_right) {
    if (world_visible() || !drawing_elements || !view_transitions_enabled() || layered(preferences.view_style) ||
        view_motion_from_gesture) {
        return;
    }
    MotionRect bounds{x, y - element_origin_y, width, height};
    auto offset = view_motion.element(id, bounds, focused, view_drawn_at);
    if (pointer_down && bounds.contains(contact_x, contact_y)) {
        offset.y += 3;
    }
    motion_hits.add(bounds, offset.x, offset.y, clip_top, clip_bottom, clip_left, clip_right);
    x += offset.x;
    y += offset.y;
    if (offset.x || offset.y) {
        element_moves++;
    }
}

void App::clear_view_canvases() {
    for (auto** texture :
         {&view_canvas, &view_previous, &view_presented, &top_canvas, &top_previous, &gesture_canvas}) {
        if (*texture) {
            s.DestroyTexture(*texture);
            *texture = nullptr;
        }
    }
    world_destination_ready = false;
    view_snapshot_ready = view_previous_ready = top_previous_ready = false;
    page_drag.reset();
}

void App::start_view_motion(Uint32 now, ViewTravel route) {
    // Push composites the view captured just before the input that
    // changed it; nothing captured (no input) means no transition.
    if (layered(preferences.view_style) && !view_previous_ready) {
        view_motion.stop();
        return;
    }
    const auto& screen = world_screen();
    view_motion.enter_x = world_visible() ? screen.enter_x : 0;
    view_motion.enter_y = world_visible() ? screen.enter_y : 0;
    view_motion.bend = world_visible() ? screen.bend : 0;
    view_motion.world_duration = 0;
    if (world_slide()) {
        using F = World::Finish;
        const auto finish = world().finish;
        view_motion.world_duration = finish == F::Terminal  ? 150
                                     : finish == F::Leather ? 245
                                     : finish == F::Neon    ? 210
                                     : world().tide         ? 235
                                                            : 185;
        // Short, reversible paths keep text at native scale. A brisk start suits
        // a switch or an LCD tab. Floating subjects settle over a longer arc.
        view_motion.world_velocity = finish == F::Terminal  ? 2.6
                                     : finish == F::LCD     ? 2.2
                                     : finish == F::Frost   ? 1.9
                                     : finish == F::Leather ? 1.25
                                     : world().tide         ? 1.05
                                                            : 1.55;
        view_motion.enter_x /= 2;
        view_motion.enter_y /= 2;
        view_motion.bend /= 2;
        if (finish == F::Orchard) {
            view_motion.world_duration = 220;
            view_motion.enter_y = 45;
            view_motion.bend = 17;
        } else if (finish == F::Frost) {
            view_motion.world_duration = 175;
            view_motion.enter_x = 62;
            view_motion.enter_y = -18;
            view_motion.bend = 0;
        } else if (finish == F::Leather) {
            view_motion.enter_x = 52;
            view_motion.enter_y = view_motion.bend = 0;
        } else if (finish == F::Standard && world().tide) {
            view_motion.enter_y = 36;
            view_motion.enter_x /= 3;
        }
        if (route == ViewTravel::Back) {
            view_motion.world_duration = view_motion.world_duration * 9 / 10;
            view_motion.world_velocity = std::max(1.8, view_motion.world_velocity);
        }
        world_destination_ready = false;
    }
    view_motion.signature = &active_signature();
    const bool horizontal = view_motion.signature->horizontal;
    const double contact = horizontal ? contact_y / 480. : contact_x / 640.;
    view_motion.signature_bias = motion_touch ? std::clamp(1. - 2 * contact, -.7, .7) : 0.;
    view_motion.start(now, route, preferences.view_style);
}

void App::capture_view_for_input(const SDL_Event& e) {
    // The input on the Animations page may turn transitions on. Capture
    // the old switch state so a layered style can preview that first change.
    if (signature_picker() || (!view_transitions_enabled() && settings.page != Page::Motion) ||
        !layered(preferences.view_style) || view_canvas_failed || view_motion.running || surfaces.empty()) {
        return;
    }
    const bool trigger = e.type == SDL_KEYDOWN || e.type == SDL_JOYBUTTONDOWN ||
                         (e.type == SDL_JOYHATMOTION && e.jhat.value) || e.type == SDL_MOUSEBUTTONUP ||
                         e.type == SDL_FINGERUP;
    if (!trigger || view_capture_frame == rendered_frames) {
        return;
    }
    SDL_Renderer* renderer = bottom_renderer();
    if (!view_previous) {
        view_previous = panel_canvas(renderer);
    }
    if (!view_previous || s.SetRenderTarget(renderer, view_previous) != 0) {
        view_canvas_failed = true;
        s.ClearError();
        return;
    }
    s.RenderSetLogicalSize(renderer, 640, 480);
    s.RenderSetClipRect(renderer, nullptr);
    s.SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
    s.SetRenderDrawColor(renderer, 0, 0, 0, 0);
    s.RenderClear(renderer);
    paint_bottom(renderer, 0);
    if (s.SetRenderTarget(renderer, nullptr) != 0) {
        throw std::runtime_error("Could not restore capture canvas");
    }
    s.RenderSetLogicalSize(renderer, 640, o.preview ? 960 : 480);
    s.RenderSetClipRect(renderer, nullptr);
    view_previous_ready = true;
    view_capture_frame = rendered_frames;
}

void App::sync_view_motion(Uint32 now) {
    auto key = std::make_tuple(view_page(), home_menu, preferences.view, preferences.layout, systems_menu, shown_system,
                               // A music tab, or a Media section, is a sideways step on the same level.
                               music_open ? mu.tab + 10 * mu.section : -1);
    bool enabled = view_transitions_enabled();
    view_motion.pace = view_pace(preferences.view_speed);
    if (last_view_style != preferences.view_style) {
        clear_view_canvases();
        view_motion.stop();
        view_motion.style = preferences.view_style;
        view_canvas_failed = false;
        last_view_style = preferences.view_style;
    }
    if (settings.page == Page::Settings && settings.from_tile) {
        settings.page = Page::Library; // a page's own tile leads straight back to Home
        home_menu = true;
    }
    if (settings.page == Page::Library) {
        settings.from_tile = false;
        settings.from_home = false; // however Home was reached again
    }
    // Home, the systems carousel and a system's games are three levels of one stack, so each step in travels
    // and each Back travels out.
    const auto level_of = [](int page, bool home, bool systems) {
        return std::make_pair(page, int(home) + 2 * int(systems));
    };
    auto level = level_of(view_page(), home_menu, systems_menu);
    if (view_seen && level != level_of(std::get<0>(last_view), std::get<1>(last_view), std::get<4>(last_view))) {
        auto parent = std::find(view_levels.begin(), view_levels.end(), level);
        if (parent != view_levels.end()) {
            view_route = ViewTravel::Back;
            view_levels.erase(parent + 1, view_levels.end());
        } else if (view_route == ViewTravel::Back) {
            view_levels = {level};
        } else {
            view_route = ViewTravel::Forward;
            view_levels.push_back(level);
        }
    } else if (!view_seen) {
        view_levels = {level};
    }
    if (world_visible() &&
        (revealing || settings.page == Page::PinPad || (view_seen && std::get<0>(last_view) == int(Page::PinPad)))) {
        view_previous_ready = top_previous_ready = world_destination_ready = false;
        view_motion.stop();
        enabled = false;
    }
    const bool same_page = settings.page == Page::Library && std::get<0>(last_view) == int(Page::Library) &&
                           home_menu == std::get<1>(last_view) && systems_menu == std::get<4>(last_view);
    // A choice on the view sheet changes the page under the sheet, and the
    // sheet's own slide away is the whole transition. A crossfade as well
    // would keep the old frame, sheet and all, over the closing sheet until
    // the fade ran out.
    if (view_seen && key != last_view && enabled && !revealing && !(same_page && (picker_open || sheet_leaving()))) {
        // Any other layout or collection change stays in place: a quick
        // crossfade, never a sideways slide of the whole screen.
        if (same_page) {
            view_route = ViewTravel::Fade;
        }
        start_view_motion(now, view_route);
        view_motion_from_gesture = page_drag.departing(); // the upper panel still crossfades on this motion
        if (view_route == ViewTravel::Back && !view_motion_from_gesture) {
            back_transitions++;
        }
        view_route = ViewTravel::Forward;
        view_transitions++;
    }
    last_view = key;
    view_seen = true;
    if (!enabled) {
        if (view_motion.active()) {
            dirty = true;
        }
        view_motion.stop();
        motion_hits.clear();
        clear_view_canvases();
        view_canvas_failed = false;
    }
}
