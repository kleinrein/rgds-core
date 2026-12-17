#pragma once

// Only called once the new profile has been accepted, or the protected destination opened.
// The destination is live throughout. Never retain a copy of the PIN panel.
void App::reveal_after_pin() {
    const bool themed = world_visible() && world().unlock != World::Unlock::None;
    emit_sound(themed ? MenuCue::Unlock : MenuCue::Confirm);
    if (!themed || !preferences.animations) {
        return;
    }
    view_previous_ready = top_previous_ready = false;
    revealing = dirty = true;
    reveal_at = s.GetTicks();
}

void App::reveal_panel(SDL_Renderer* r, int y, bool lower) {
    const double t = double(reveal_age) / reveal_ms;
    const int origin = lower ? 480 : 0;
    const SDL_Rect clip{0, y, 640, 480};
    s.RenderSetClipRect(r, &clip);
    s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    const Color white{255, 255, 255};
    using U = World::Unlock;
    if (world().unlock == U::Blizzard) {
        // Wind shears the ice into horizontal bands, crossing both panels.
        for (int i = 0; i < 24; ++i) {
            const int delay = ((i + origin / 20) * 7) % 13;
            const int edge = int(680 * ViewMotion::ease((t - delay * .017) * 1.30));
            if (edge >= 640) {
                continue;
            }
            blend_rect(r, edge, y + i * 20, 640 - edge, 20, {10, 41, 79}, 251);
            blend_rect(r, edge, y + i * 20, 7, 20, {148, 249, 252}, 232);
            blend_rect(r, edge - 40, y + i * 20 + 9, 77, 2, white, 167);
        }
    } else if (world().unlock == U::Bloom) {
        // A bright canopy parts in alternating tapered strips.
        for (int i = 0; i < 16; ++i) {
            const double delay = std::abs(i - 7.5) * .023;
            const int h = int(510 * (1 - ViewMotion::ease((t - delay) * 1.24)));
            if (h < 1) {
                continue;
            }
            const int top = lower ? y + 480 - h : y;
            const int tip = lower ? top : top + h;
            blend_rect(r, 40 * i, top, 40, h, i % 2 ? Color{9, 98, 72} : Color{17, 132, 83}, 251);
            alpha_round(r, 40 * i, tip - 20, 40, 40, 20, {255, 191, 52}, 248);
        }
    } else if (world().unlock == U::Decode) {
        // Staggered bit columns clear from the top of the upper display down through the hinge.
        for (int col = 0; col < 20; ++col) {
            const int cut = int(1040 * ViewMotion::ease((t - (col * 13 % 17) * .016) * 1.38)) - origin;
            if (cut >= 510) {
                continue;
            }
            const int x = 32 * col;
            blend_rect(r, x, y + std::max(cut, 0), 32, std::max(0, 480 - cut), {1, 10, 4}, 247);
            if (cut < -40) {
                continue;
            }
            blend_rect(r, x, y + cut - 22, 30, 54, {0, 241, 67}, 102);
            blend_rect(r, x, y + cut, 30, 5, {161, 255, 159}, 255);
            for (int bit = 0; bit < 4; ++bit) {
                blend_rect(r, x + 3 + bit * 7, y + cut + 12, 4, (col + bit) % 3 ? 7 : 2, white, 209);
            }
        }
    } else if (world().unlock == U::Horizon) {
        // Twin neon horizons recede from the hinge.
        int h = int(480 * (1 - ViewMotion::ease(t * 1.14)));
        const int edge = lower ? y + 480 - h : y + h;
        if (h > 0) {
            blend_rect(r, 0, lower ? edge : y, 640, h, {24, 2, 56}, 236);
            for (int i = 0; i < 9; ++i) {
                const int dy = i * i * 2;
                blend_rect(r, 0, edge + (lower ? dy : -dy), 640, 3, {255, 46, 208}, 238 - i * 25);
            }
            blend_rect(r, 0, edge - 5, 640, 10, {251, 78, 220}, 176);
            blend_rect(r, 0, edge, 640, 3, {113, 251, 255}, 255);
        }
    } else if (world().unlock == U::Folio) {
        // Pull the two lined covers back, catching light on the brass rails.
        const int w = int(640 * (1 - ViewMotion::ease((t - (lower ? .08 : 0)) * 1.14)));
        if (w > 0) {
            const int left = lower ? 640 - w : 0, edge = lower ? left : w;
            blend_rect(r, left, y, w, 480, {73, 33, 17}, 248);
            blend_rect(r, edge - 15, y, 30, 480, {23, 9, 4}, 112);
            blend_rect(r, edge - 4, y, 8, 480, {202, 143, 69}, 255);
            blend_rect(r, edge - 2, y, 3, 480, {255, 236, 182}, 255);
            for (int i = 0; i < 480; i += 14) {
                blend_rect(r, edge + (lower ? 22 : -24), y + i, 2, 9, {248, 201, 139}, 222);
            }
        }
    } else if (world().unlock == U::Surf) {
        // One crest runs from the bottom edge to the sky. Narrow strips share their edges exactly.
        const double u = ViewMotion::ease(std::min(1., t * 1.24));
        const int water = y + 1010 - origin - int(1100 * u);
        // Batch each colour in one submission. Each strip shares its crest across all four passes.
        if (water > y + 560) {
            blend_rect(r, 0, y, 640, 480, {3, 78, 169}, int(168 * (1 - u)));
        } else if (water >= y - 48) {
            constexpr int step = 4;
            std::array<SDL_Rect, 640 / step> strips;
            std::array<int, 640 / step> crests;
            for (int i = 0; i < int(strips.size()); ++i) {
                const int x = i * step;
                const int wave = int(22 * std::sin(x * .013 + t * 10) + 8 * std::sin(x * .04 - t * 7));
                crests[i] = water + wave;
                strips[i] = {x, y, step, std::max(0, crests[i] - y)};
            }
            s.SetRenderDrawColor(r, 3, 78, 169, Uint8(168 * (1 - u)));
            s.RenderFillRects(r, strips.data(), int(strips.size()));
            auto band = [&](int offset, int height, Color colour, Uint8 alpha) {
                for (size_t i = 0; i < strips.size(); ++i) {
                    strips[i].y = crests[i] + offset;
                    strips[i].h = height;
                }
                s.SetRenderDrawColor(r, colour.r, colour.g, colour.b, alpha);
                s.RenderFillRects(r, strips.data(), int(strips.size()));
            };
            band(-54, 52, {0, 179, 245}, 86);
            band(-18, 28, {67, 247, 251}, 154);
            band(-3, 7, white, 235);
        }
        for (int i = 0; i < 4; ++i) {
            const int cx = int(900 * t) - 112 - i * 68;
            const int cy = water + 22 + i * 29 + int(24 * std::sin(14 * t + i));
            if (cy > y - 50 && cy < y + 530) {
                world_fish(r, cx, cy, 66 - 6 * i, i, true);
            }
        }
    } else {
        // Slatted shutters peel apart in opposing directions, starting at the hinge.
        for (int row = 0; row < 8; ++row) {
            const int band = lower ? row : 7 - row;
            const double open = ViewMotion::ease((t - band * .026) * 1.65);
            const int w = int(320 * (1 - open)), top = y + 60 * row;
            if (w <= 0) {
                continue;
            }
            for (int side = 0; side < 2; ++side) {
                const int left = side ? 640 - w : 0, edge = side ? left : w - 1;
                blend_rect(r, left, top, w, 60, theme.at("slot"), 235);
                blend_rect(r, left, top, w, 3, theme.at("panel"), 230);
                blend_rect(r, left, top + 56, w, 4, theme.at("line"), 245);
                blend_rect(r, edge - 2, top, 4, 60, theme.at("accent"), 230);
                if (w > 40) {
                    const int x = edge + (side ? 18 : -18);
                    blend_rect(r, x - 4, top + 23, 8, 8, theme.at("accent"), 210);
                    blend_rect(r, x - 2, top + 23, 4, 3, white, 190);
                }
            }
        }
    }
    world_layers(r, y, lower, false, 1., true);
    s.RenderSetClipRect(r, nullptr);
    s.SetRenderDrawBlendMode(r, o.game_menu ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
}
