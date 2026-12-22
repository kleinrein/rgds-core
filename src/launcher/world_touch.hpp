#pragma once

// Transform only the artwork. Hit testing keeps the original bounds, even for angled tiles.
// The upper scene takes the newest impulse. Each control can finish its own rebound.
App::WorldResponse App::world_response(const HomeTile* target, bool neighbours) const {
    if (!world_visible() || launching || chat_open || picker_open || cc.shade.visible() || mu.lid_dark ||
        (!target && !preferences.animations)) {
        return {};
    }
    const Uint32 now = s.GetTicks();
    const bool direct = !target || (target->contains(down_x, down_y) && target->contains(contact_x, contact_y));
    const bool held = pointer_down && !finger_dragged && (direct || (neighbours && preferences.animations));
    int x = finger_x, y = finger_y;
    double t = held ? 0 : 1;
    if (!held) {
        if (!preferences.animations) {
            return {};
        }
        for (size_t i = 0; i < blooms.size(); ++i) {
            const auto& tap = blooms[(next_bloom + blooms.size() - 1 - i) % blooms.size()];
            if (tap.pack != world_index || tap.page != settings.page || tap.home != home_menu ||
                tap.activity != playing_world() || (target && !neighbours && !target->contains(tap.x, tap.y))) {
                continue;
            }
            x = tap.x;
            y = tap.y;
            t = (now - tap.at) / double(TouchBloom::lifetime);
            break;
        }
        if (t >= 1) {
            return {};
        }
    }
    if (!preferences.animations) {
        return {0, 2, -2};
    }
    const double press =
        held ? .48 + .52 * ViewMotion::ease(std::min(1., (now - pointer_at) / 100.)) : (1 - t) * (1 - t);
    const double bounce = held ? 0 : std::sin(t * 7.5) * (1 - t);
    const double side = (x - 320) / 320.;
    double u = press - bounce, dx = 0, dy = 0, grow = 0;
    using S = ThemeMotion::Shape;
    const auto shape = active_signature().shape;
    if (target && neighbours && !(held ? direct : target->contains(x, y))) {
        // Water displaces nearby floats, planets orbit and soft objects hop in sympathy.
        // Shelves, panels and other fixed objects stay anchored.
        const double rx = target->box.x + target->box.w / 2 - x;
        const double ry = target->box.y + target->box.h / 2 - y;
        const double distance = std::hypot(rx, ry);
        if (distance < 1 || distance >= 310 || y >= 410) {
            return {};
        }
        const double falloff = (310 - distance) / 235.;
        const double wave = (held ? press : (1 - t) * std::cos(8 * t)) * falloff;
        if (shape == S::Tide || shape == S::Ripple || shape == S::Splash) {
            dx = 8 * wave * rx / distance;
            dy = wave * (6 * ry / distance - 4);
        } else if (shape == S::Orbit) {
            dx = -9 * wave * ry / distance;
            dy = 9 * wave * rx / distance;
        } else if (shape == S::Petals || shape == S::Leaves) {
            dy = -7 * wave;
            grow = 4 * wave;
        } else if (shape == S::Groove) {
            dx = 5 * wave * (rx > 0 ? 1 : -1);
        }
        return {int(std::round(dx)), int(std::round(dy)), int(std::round(grow))};
    }
    switch (shape) {
    case S::Tide:
        dy = 8 * u;
        dx = side * 6 * bounce;
        grow = -8 * u;
        break;
    case S::Express:
        dx = 9 * u;
        dy = 2 * press;
        break;
    case S::Shutter:
        grow = -14 * press;
        dy = 2 * u;
        break;
    case S::Ripple:
        dy = 5 * u;
        dx = 7 * side * u;
        grow = -5 * u;
        break;
    case S::Petals:
        dy = 6 * press - 12 * bounce;
        grow = -12 * press + 8 * bounce;
        break;
    case S::Race:
        dx = 12 * bounce - 5 * press;
        grow = 5 * u;
        break;
    case S::Envelope:
        dx = 6 * u;
        dy = -7 * u;
        grow = 4 * press;
        break;
    case S::Curtains:
        dy = 7 * press - 9 * bounce;
        grow = -6 * u;
        break;
    case S::Crown:
        dy = -7 * u;
        grow = 8 * u;
        break;
    case S::Pixels:
        dy = 4 * std::round(u * 1.5);
        grow = -4 * std::round(2 * u);
        break;
    case S::Groove:
        dy = -10 * u;
        dx = side * 5 * u;
        break;
    case S::Orbit:
        dx = -side * 10 * u;
        dy = -5 * u;
        grow = 6 * u;
        break;
    case S::Peaks:
        dx = 7 * u;
        dy = -4 * u;
        break;
    case S::Leaves:
        dy = 5 * press - 12 * bounce;
        dx = -4 * bounce;
        grow = -8 * u;
        break;
    case S::Binding:
        dy = 3 * press;
        grow = -5 * press;
        break;
    case S::Neon:
        dx = 5 * u;
        dy = 4 * u;
        grow = -6 * u;
        break;
    case S::Splash:
        dy = 10 * press - 11 * bounce;
        grow = -7 * press;
        break;
    case S::Scan:
        dx = 8 * press;
        grow = -4 * press;
        break;
    case S::Core:
        dy = 4 * u;
        break;
    }
    return {
        int(std::round(dx)), int(std::round(dy)), int(std::round(grow)), std::min(1., press + std::abs(bounce)), x, y};
}

App::WorldResponse App::world_button(SDL_Rect& b) const {
    const HomeTile button{b, 0};
    auto response = world_response(&button);
    response.dx = std::clamp(response.dx, -4, 4);
    response.dy = std::clamp(response.dy, -4, 4);
    response.move(b);
    return response;
}

// A contact settles inward. On lift, its ornaments travel out along the pack's own paths.
// Draw in screen space after the page and shade, inside the lower display's clip.
void App::world_touch(SDL_Renderer* r, int x, int y, double phase, bool held, bool drag) {
    const double t = held ? 0 : phase, ease = 1 - (1 - t) * (1 - t);
    const int opacity = int(244 * (1 - t * t));
    const int radius = drag ? 12 : held ? 18 + int(6 * (1 - phase) * (1 - phase)) : 18 + int(15 * ease);
    const Color accent = theme.at("accent"), edge = theme.at("on_accent");
    const int reach = radius + 9 + int(10 * ease);
    auto arc = [&](int rad, double start, double length, int weight) {
        feedback_arc(r, x, y, rad, start, length, accent, opacity, weight);
    };
    using S = ThemeMotion::Shape;
    const auto shape = active_signature().shape;
    // Leave the contact clear. The material and ornaments carry the feedback.
    if (drag) {
        alpha_round(r, x - 5, y - 2, 10, 4, 2, edge, opacity);
        alpha_round(r, x - 3, y - 1, 6, 2, 1, accent, opacity);
        return;
    }
    auto mark = [&](int dx, int dy, int w, int h, int round = 0) {
        alpha_round(r, x + dx - w / 2 - 1, y + dy - h / 2 - 1, w + 2, h + 2, round + 1, edge, opacity * 3 / 4);
        alpha_round(r, x + dx - w / 2, y + dy - h / 2, w, h, round, accent, opacity);
    };
    // Five-column stamps use contiguous runs, keeping the smallest details three pixels wide.
    auto stamp = [&](int dx, int dy, std::array<int, 5> rows) {
        // Outline the entire stamp first so adjacent rows meet without seams.
        for (int border : {1, 0}) {
            for (int row = 0; row < 5; ++row) {
                for (int i = 0; i < 5;) {
                    int first = i;
                    while (i < 5 && (rows[row] & (16 >> i))) {
                        ++i;
                    }
                    if (i > first) {
                        alpha_round(r, x + dx + 3 * first - 7 - border, y + dy + 3 * row - 7 - border,
                                    3 * (i - first) + 2 * border, 3 + 2 * border, border, border ? edge : accent,
                                    border ? opacity * 3 / 4 : opacity);
                    }
                    ++i;
                }
            }
        }
    };
    switch (shape) {
    case S::Tide:
        for (int i = -1; i <= 1; ++i) {
            const int bx = x + i * 23 + int(5 * std::sin(6 * t + i)), by = y - reach + 13 * std::abs(i) - int(9 * t);
            feedback_arc(r, bx, by, 5 + i, 0, 1, accent, opacity, 2);
            alpha_round(r, bx - 3, by - 4, 3, 3, 1, edge, opacity);
        }
        break;
    case S::Express:
        for (int i = 0; i < 3; ++i) {
            mark(-reach - i * 6, (i - 1) * 9, 10 + i * 5, 3, 1);
            mark(reach - i * 9, -12 - i * 8 - int(15 * t * t), 6 + i * 3, 6 + i * 3, 6);
        }
        break;
    case S::Shutter:
        for (int a : {-1, 1}) {
            for (int b : {-1, 1}) {
                int d = reach - 6 - int(8 * std::sin(t * 6));
                mark(a * (d - 4), b * d, 11, 3);
                mark(a * d, b * (d - 4), 3, 11);
            }
        }
        break;
    case S::Ripple:
        arc(radius + 6, .17, .66, 2);
        arc(radius + 11 + int(9 * t), .35, .30, 2);
        stamp(int(13 * std::sin(4 * t)), -reach, {4, 14, 31, 14, 2});
        break;
    case S::Petals:
        for (int i = -1; i <= 1; ++i) {
            stamp(i * reach, -reach + std::abs(i) * 15 + int(24 * t * t), {10, 31, 31, 14, 4});
        }
        break;
    case S::Race:
        for (int i = 0; i < 6; ++i) {
            mark(reach + (i % 3) * 6, (i / 3) * 12 + (i % 2) * 6 - 9, 6, 6);
        }
        mark(-reach, 0, 16 + int(20 * ease), 4);
        break;
    case S::Envelope:
        stamp(reach, -int(reach * .68) - int(15 * t * t), {31, 17, 10, 17, 31});
        for (int i = 0; i < 3; ++i) {
            mark(-reach - i * 8, 5 + i * 3, 5, 2);
        }
        break;
    case S::Curtains:
        for (int a : {-1, 1}) {
            stamp(a * reach, -14 - int(22 * t + a * 7 * std::cos(6 * t)), {7, 5, 4, 28, 28});
        }
        break;
    case S::Crown:
        stamp(0, -reach, {4, 21, 31, 31, 14});
        for (int a : {-1, 1}) {
            stamp(a * reach, int(36 * t * t) - 6, {4, 14, 17, 14, 4});
        }
        break;
    case S::Pixels:
        for (int a : {-1, 1}) {
            for (int b : {-1, 1}) {
                int d = 18 + 6 * int(4 * t);
                mark(a * d, b * d, 8, 8);
                mark(a * (d + 9), b * (d - 9), 4, 4);
            }
        }
        break;
    case S::Groove:
        for (int i = 0; i < 2; ++i) {
            arc(radius + 6, i * .5 + t * .48, .30, 2);
            arc(radius + 11, i * .5 + t * .48 + .07, .16, 3);
        }
        break;
    case S::Orbit:
        for (int i = 0; i < 3; ++i) {
            double angle = i * 2.094 + 2.4 * ease;
            stamp(int(reach * std::cos(angle)), int(reach * std::sin(angle)), {4, 4, 31, 4, 4});
        }
        break;
    case S::Peaks:
        for (int a : {-1, 1}) {
            stamp(a * reach + int(6 * std::sin(t * 7)), int(28 * t) - a * 12, {21, 14, 31, 14, 21});
        }
        break;
    case S::Leaves:
        for (int side : {-1, 1}) {
            stamp(side * reach, -12 - int(36 * t - 54 * t * t),
                  side > 0 ? std::array<int, 5>{7, 15, 30, 28, 16} : std::array<int, 5>{28, 30, 15, 7, 1});
        }
        mark(0, -reach, 9, 11, 4);
        break;
    case S::Binding:
        for (int side : {-1, 1}) {
            for (int i = -2; i <= 2; ++i) {
                mark(10 * i, side * radius, 6, 2, 1);
            }
        }
        break;
    case S::Neon:
        for (int a : {-1, 1}) {
            for (int i = 0; i < 3; ++i) {
                stamp(a * (reach + 8 * i), int(-a * 26 * ease) + i * 4, {3, 6, 12, 24, 16});
            }
        }
        break;
    case S::Splash:
        for (int a : {-1, 1}) {
            stamp(a * reach, int(63 * t * t - 41 * t) - 15, {4, 4, 14, 31, 14});
            mark(a * (reach - 12), -reach + int(64 * t * t), 6, 8, 3);
        }
        break;
    case S::Scan:
        for (int a : {-1, 1}) {
            int d = reach + int(t * 6) % 2 * 5;
            mark(a * d, 0, 3, 24);
            mark(a * (d + 6), a * 12, 14, 3);
            mark(a * (d + 14), a * 12, 6, 6);
        }
        mark(0, int(30 * t) - 15, 22, 2);
        break;
    case S::Core:
        mark(0, -reach, 12, 3);
        mark(0, reach, 12, 3);
        break;
    }
}
