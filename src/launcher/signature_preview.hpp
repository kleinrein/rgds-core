#pragma once

void App::show_signatures() {
    std::vector<std::string> names{"World default"};
    for (const auto& motion : theme_motions) {
        names.emplace_back(motion.title);
    }
    show_picker("Theme motion", names, signature_index(), [this](int choice) {
        preferences.motions[motion_scope()] = choice ? signature_at(choice).key() : "default";
        preferences.view_style = ViewStyle::Theme;
        remember_appearance();
    });
    replay_signature();
}

void App::replay_signature() {
    // Start on the side already showing, so replay never flashes back to day.
    const auto now = s.GetTicks();
    const bool night = preview_choice >= 0 && preferences.animations &&
                       ((signature_preview.travel == ViewTravel::Forward) == (signature_preview.fade(now) >= .5));
    preview_choice = picker_focus;
    signature_preview.signature = &signature_at(picker_focus);
    signature_preview.pace = view_pace(preferences.view_speed);
    const double position = signature_preview.signature->horizontal ? contact_y / 480. : contact_x / 640.;
    signature_preview.signature_bias = motion_touch ? std::clamp(1. - 2 * position, -.7, .7) : 0.;
    signature_preview.start(now, night ? ViewTravel::Back : ViewTravel::Forward, ViewStyle::Theme);
    if (!preferences.animations) {
        signature_preview.stop();
    }
    dirty = true;
}

// One quiet day-to-night scene gives every motion the same landmarks.
void App::signature_scene(SDL_Renderer* r, int y, bool night) {
    const int left = night ? 0 : 64;
    const Color sky = night ? Color{19, 27, 63} : Color{162, 221, 241};
    const Color light = night ? Color{255, 246, 197} : Color{255, 234, 159};
    tint_rect(r, left, y, 512, 304, sky);
    if (night) {
        for (int i = 0; i < 37; ++i) {
            const auto seed = ViewMotion::hash(i + 91);
            const int x = left + 14 + int(seed % 480), top = y + 12 + int((seed >> 10) % 137);
            tint_rect(r, x, top, 2, 2, light);
            if (i % 5 == 0) {
                tint_rect(r, x - 2, top, 6, 2, light);
                tint_rect(r, x, top - 2, 2, 6, light);
            }
        }
        alpha_round(r, left + 329, y + 41, 74, 74, 37, light, 255);
        alpha_round(r, left + 346, y + 29, 70, 70, 35, sky, 255);
    } else {
        alpha_round(r, left + 78, y + 43, 82, 82, 41, light, 255);
        for (int x : {24, 302, 368}) {
            const int top = y + (x == 302 ? 46 : 95);
            alpha_round(r, left + x, top, 92, 15, 7, {255, 255, 253}, 205);
            alpha_round(r, left + x + 24, top - 12, 44, 21, 10, {255, 255, 253}, 205);
        }
    }
    for (int layer = 0; layer < 3; ++layer) {
        const Color day[] = {{102, 179, 176}, {55, 140, 134}, {22, 98, 106}};
        const Color dusk[] = {{67, 76, 139}, {44, 52, 105}, {24, 35, 78}};
        for (int x = 0; x < 512; x += 4) {
            const double u = x * .016 + 2.3 * layer;
            const int h = 146 - layer * 47 + int(28 * std::sin(u) + 7 * std::sin(2 * u));
            tint_rect(r, left + x, y + 304 - h, 4, h, night ? dusk[layer] : day[layer]);
        }
    }
    for (int x : {206, 246, 286}) {
        const int top = y + (x == 246 ? 157 : 180);
        const Color wall = night ? Color{115, 99, 135} : Color{255, 231, 184};
        tint_rect(r, left + x, top, 36, 38, wall);
        for (int i = 0; i < 10; ++i) {
            tint_rect(r, left + x - 2 + 2 * i, top - 2 * i, 40 - 4 * i, 2, night ? Color{43, 35, 81} : Color{189, 76, 57});
        }
        for (int dx : {6, 22}) {
            tint_rect(r, left + x + dx, top + 9, 8, 12, night ? light : Color{63, 99, 116});
        }
    }
}

void App::signature_top(SDL_Renderer* r, int y) {
    const SDL_Rect area{64, y + 88, 512, 304};
    if (!preview_night) {
        preview_night = s.CreateTexture(r, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, area.w, area.h);
        if (preview_night && s.SetRenderTarget(r, preview_night) == 0) {
            s.RenderSetLogicalSize(r, area.w, area.h);
            s.RenderSetClipRect(r, nullptr);
            signature_scene(r, 0, true);
            if (s.SetRenderTarget(r, nullptr) != 0) {
                throw std::runtime_error("Could not restore motion preview");
            }
            s.RenderSetLogicalSize(r, 640, o.preview ? 960 : 480);
        } else {
            if (preview_night) {
                s.DestroyTexture(preview_night);
                preview_night = nullptr;
            }
            signature_preview.stop();
            s.ClearError();
        }
    }
    rect(r, 0, y, 640, 480, "background");
    round_rect(r, 58, y + 82, 524, 316, 8, "line");
    signature_scene(r, area.y, false);
    if (preview_night) {
        if (signature_preview.running) {
            draw_reveal(r, preview_night, area.w, area.h, area, signature_preview, s.GetTicks());
            ++preview_frames;
        } else if (signature_preview.travel == ViewTravel::Forward) {
            s.RenderCopy(r, preview_night, nullptr, &area);
        }
    }
    const auto& motion = signature_at(picker_focus);
    const auto centered = [&](const std::string& name, int cy, int size, const char* ink) {
        const int width = std::min(560, label_width(name, size, false));
        raw_label(r, name, 320 - width / 2, centred_label_y(name, size, y + cy), size, ink, width);
    };
    centered(locale.text(motion.title), 31, 26, "ink");
    const auto& w = world();
    centered(w.id.empty() ? w.name : w.name + " · " + (w.variation_id.empty() ? locale.text("Original") : w.variation_name), 63, 17, "muted");
    centered(locale.text(!preferences.animations ? "Interface animations are off"
             : !preview_night ? "Preview unavailable"
             : !preferences.view_animations ? "Preview only · View transitions are off"
             : signature_preview.travel == ViewTravel::Back ? "Back" : "Forward"), 436, 18, "muted");
}
