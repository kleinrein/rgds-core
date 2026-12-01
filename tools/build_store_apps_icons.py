#!/usr/bin/env python3
"""Draw rich icons for the Store Home tile, Apps system shelf, and Calculator app.

Writes:
- assets/icons/store.bmp       (128 x 128, 32-bit BGRA alpha BMP, 116 px optical bound)
- assets/systems/apps.bmp      (128 x 128, 32-bit BGRA alpha BMP, 116 px optical bound)
- apps/calculator/icon.png     (256 x 256, RGBA PNG, 232 px optical bound)

Matched to the launcher's DS-era hardware menu icon family (assets/icons/*.bmp) and
system hardware family (assets/systems/*.bmp): flat satin/matte surfaces with tight
precision chamfers, subtle material grain, crisp edges on pure transparency, and the
brushed-silver / charcoal-graphite / medium-royal-blue palette.

    .cache/venv/bin/python tools/build_store_apps_icons.py [--png-dir previews/]
"""
import argparse
from pathlib import Path
import struct

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
STORE_OUT = ROOT / 'assets/icons/store.bmp'
APPS_OUT = ROOT / 'assets/systems/apps.bmp'
CALC_OUT = ROOT / 'apps/calculator/icon.png'

SIZE = 128
FIT_SIZE = 116


def write_bmp(path, rgba):
    path.parent.mkdir(parents=True, exist_ok=True)
    bgra = rgba[..., [2, 1, 0, 3]].tobytes()
    dib = struct.pack('<IiiHHIIiiII', 108, SIZE, -SIZE, 1, 32, 3, len(bgra), 0, 0, 0, 0)
    dib += struct.pack('<5I', 0xff0000, 0xff00, 0xff, 0xff000000, 0x73524742) + bytes(48)
    path.write_bytes(struct.pack('<2sIHHI', b'BM', 122 + len(bgra), 0, 0, 122) + dib + bgra)


def fit_to_canvas(rgba, fit_size=FIT_SIZE, canvas_size=SIZE):
    img = Image.fromarray(rgba)
    bounds = img.getchannel('A').point(lambda a: 255 if a > 8 else 0).getbbox()
    if bounds:
        img = img.crop(bounds)
    img.thumbnail((fit_size, fit_size), Image.Resampling.LANCZOS)
    canvas = Image.new('RGBA', (canvas_size, canvas_size), (0, 0, 0, 0))
    canvas.alpha_composite(img, ((canvas_size - img.width) // 2, (canvas_size - img.height) // 2))
    return np.array(canvas, dtype=np.uint8)


def hexa(value):
    return np.array([int(value[i:i + 2], 16) for i in (1, 3, 5)], dtype=np.float32)


def srgb_to_linear(c):
    return np.power(np.clip(c / 255.0, 0.0, 1.0), 2.2)


def linear_to_srgb(c):
    return np.power(np.clip(c, 0.0, 1.0), 1.0 / 2.2) * 255.0


def sd_rrect(px, py, x0, y0, x1, y1, r):
    cx, cy = (x0 + x1) * 0.5, (y0 + y1) * 0.5
    hx, hy = (x1 - x0) * 0.5 - r, (y1 - y0) * 0.5 - r
    qx, qy = np.abs(px - cx) - hx, np.abs(py - cy) - hy
    return np.hypot(np.maximum(qx, 0.0), np.maximum(qy, 0.0)) + np.minimum(np.maximum(qx, qy), 0.0) - r


def sd_trapezoid_bag(px, py, cx, top_y, bot_y, top_hw, bot_hw, r):
    t = np.clip((py - top_y) / (bot_y - top_y), 0.0, 1.0)
    hw = top_hw * (1.0 - t) + bot_hw * t - r
    hy = (bot_y - top_y) * 0.5 - r
    cy = (top_y + bot_y) * 0.5
    qx = np.abs(px - cx) - hw
    qy = np.abs(py - cy) - hy
    return np.hypot(np.maximum(qx, 0.0), np.maximum(qy, 0.0)) + np.minimum(np.maximum(qx, qy), 0.0) - r


def sd_arch_handle(px, py, cx, base_y, peak_y, half_span, tube_r):
    arch_y = peak_y + half_span
    dy_leg = np.maximum(0.0, np.maximum(arch_y - py, py - base_y))
    d_left = np.hypot(px - (cx - half_span), dy_leg)
    d_right = np.hypot(px - (cx + half_span), dy_leg)
    dx_arc = px - cx
    dy_arc = py - arch_y
    rad = np.hypot(dx_arc, dy_arc)
    d_arc = np.where(py <= arch_y, np.abs(rad - half_span), np.inf)
    return np.minimum(np.minimum(d_left, d_right), d_arc) - tube_r


def shade_machined(
    sd,
    bevel,
    top_col,
    bot_col,
    py,
    y0,
    y1,
    highlight_col='#ffffff',
    rim_dark_col='#222830',
    spec_strength=0.28,
    spec_power=36.0,
    top_rim_gain=0.45,
    outer_dark=0.55,
    grain=0.012,
    rng=None,
):
    """Flat-topped satin/matte industrial hardware shader with tight precision chamfer bevel.

    Matches the exact surface finish of save.bmp, controls.bmp, shaders.bmp, and display.bmp:
    a flat gently-graded face with a tight, crisp rounded chamfer only at the outer `bevel` pixels.
    """
    u = np.clip(-sd / max(bevel, 1e-4), 0.0, 1.0)
    gy, gx = np.gradient(sd)
    glen = np.hypot(gx, gy) + 1e-6
    nx_2d, ny_2d = gx / glen, gy / glen

    # Flat top for u >= 1.0, quarter-circle bevel transition for u in [0, 1)
    # Using smooth quarter-round profile: slope is 0 inside, curves steeply only near outer edge
    bevel_mask = np.clip(1.0 - u, 0.0, 1.0)
    slope = bevel_mask / np.sqrt(np.maximum(1.0 - bevel_mask * bevel_mask, 0.04))
    slope = np.clip(slope * 0.95, 0.0, 2.4)
    nx = nx_2d * slope
    ny = ny_2d * slope
    nz = np.ones_like(nx)
    nlen = np.sqrt(nx * nx + ny * ny + nz * nz)
    nx /= nlen
    ny /= nlen
    nz /= nlen

    # Key light from upper-left-front (matches navigation-source / game-menu-source)
    lx, ly, lz = -0.36, -0.68, 0.64
    llen = np.sqrt(lx * lx + ly * ly + lz * lz)
    lx, ly, lz = lx / llen, ly / llen, lz / llen

    ndotl = np.clip(nx * lx + ny * ly + nz * lz, 0.0, 1.0)
    hx, hy, hz = lx, ly, lz + 1.0
    hlen = np.sqrt(hx * hx + hy * hy + hz * hz)
    hx, hy, hz = hx / hlen, hy / hlen, hz / hlen
    ndoth = np.clip(nx * hx + ny * hy + nz * hz, 0.0, 1.0)

    # Specular mostly on bevel & subtle broad sheen on flat top
    spec = (ndoth**spec_power) * spec_strength * (0.25 + 0.75 * bevel_mask)

    # Crisp upper-left chamfer highlight (gives that tactile molded edge in shaders.bmp / save.bmp)
    top_catch = np.clip(-ny * 0.85 - nx * 0.35, 0.0, 1.0) * bevel_mask * (1.0 - 0.5 * bevel_mask)

    ty = np.clip((py - y0) / max(y1 - y0, 1.0), 0.0, 1.0)[..., None]
    albedo = srgb_to_linear(hexa(top_col)) * (1.0 - ty) + srgb_to_linear(hexa(bot_col)) * ty

    if grain > 0.0 and rng is not None:
        noise = rng.normal(0.0, grain, size=sd.shape).astype(np.float32)
        albedo = np.clip(albedo + noise[..., None], 0.005, 1.0)

    # Subtle flat-face directional lighting
    diffuse = 0.74 + 0.28 * ndotl
    # Dark outer rim on steep bottom/side edge (replaces cartoon outline with physical chamfer shadow)
    rim_t = np.clip(bevel_mask**1.6 * (0.45 + 0.55 * np.clip(ny * 0.7 + nx * 0.2 + 0.3, 0.0, 1.0)), 0.0, 1.0)
    rim_col = srgb_to_linear(hexa(rim_dark_col))
    hi_col = srgb_to_linear(hexa(highlight_col))

    lit = albedo * diffuse[..., None]
    lit = lit * (1.0 - outer_dark * rim_t[..., None]) + rim_col * (outer_dark * rim_t[..., None])
    lit = lit + hi_col * (top_rim_gain * top_catch[..., None]) + spec[..., None]
    return linear_to_srgb(lit)


def shade_recess_shadow(canvas, hole_sd, depth=3.5, strength=0.45):
    """Darken inner cavity walls/floor around a recessed cutout (like shaders.bmp / controls.bmp)."""
    # Inside hole (hole_sd < 0), darken near top-left edge where wall casts shadow
    inside = np.clip(-hole_sd, 0.0, depth * 2.0)
    wall = np.exp(-inside / max(depth * 0.55, 0.5)) * strength
    gy, gx = np.gradient(hole_sd)
    glen = np.hypot(gx, gy) + 1e-6
    nx, ny = gx / glen, gy / glen
    # Top and left inner walls cast shadow downward-right
    dir_w = np.clip(0.55 + 0.45 * (ny * 0.8 + nx * 0.4), 0.2, 1.0)
    occ = np.where(hole_sd < 0.0, wall * dir_w, 0.0)[..., None]
    canvas[..., :3] = canvas[..., :3] * (1.0 - occ)


def composite(canvas, rgb, cov):
    m = cov[..., None]
    canvas[..., :3] = canvas[..., :3] * (1.0 - m) + rgb * m
    canvas[..., 3:] = canvas[..., 3:] * (1.0 - m) + m


def finish_canvas(canvas, out_size, ss):
    small = canvas.reshape(out_size, ss, out_size, ss, 4).mean(axis=(1, 3))
    alpha = small[..., 3:4]
    rgb = np.where(alpha > 1e-4, small[..., :3] / np.maximum(alpha, 1e-4), 0.0)
    return np.dstack([np.clip(rgb, 0.0, 255.0), np.clip(alpha * 255.0, 0.0, 255.0)]).round().astype(np.uint8)


# ---------------------------------------------------------------------------
# 1. Store icon (assets/icons/store.bmp)
# ---------------------------------------------------------------------------


def render_store():
    ss = 6
    n = SIZE * ss
    axis = (np.arange(n, dtype=np.float32) + 0.5) / ss
    px, py = np.meshgrid(axis, axis)
    cov = lambda d: np.clip(0.5 - d * ss, 0.0, 1.0)
    rng = np.random.default_rng(101)
    canvas = np.zeros((n, n, 4), dtype=np.float32)

    # 1. Medium royal-blue arched tote handle (behind bag mouth, crisp bevels)
    handle_d = sd_arch_handle(px, py, 64.0, 42.0, 11.0, 19.0, 4.4)
    handle_rgb = shade_machined(
        handle_d,
        bevel=3.0,
        top_col='#1f84ea',
        bot_col='#0d5cc0',
        py=py,
        y0=10.0,
        y1=42.0,
        highlight_col='#86cbff',
        rim_dark_col='#093c7e',
        spec_strength=0.30,
        top_rim_gain=0.55,
        outer_dark=0.50,
        grain=0.004,
        rng=rng
    )
    composite(canvas, handle_rgb, cov(handle_d))

    # 2. Architectural brushed-silver shopping bag body (flat satin front + crisp 3.2px chamfer)
    bag_d = sd_trapezoid_bag(px, py, 64.0, 32.0, 117.0, 37.0, 46.0, 9.0)
    bag_rgb = shade_machined(
        bag_d,
        bevel=3.4,
        top_col='#d7dee6',
        bot_col='#9ea8b3',
        py=py,
        y0=32.0,
        y1=117.0,
        highlight_col='#ffffff',
        rim_dark_col='#2c333b',
        spec_strength=0.22,
        top_rim_gain=0.55,
        outer_dark=0.58,
        grain=0.007,
        rng=rng
    )
    # Subtle side gusset crease lines near left/right lower faces
    t_h = np.clip((py - 46.0) / 70.0, 0.0, 1.0)
    gusset_x = 32.0 * (1.0 - t_h) + 40.5 * t_h
    gusset = np.exp(-((np.abs(px - 64.0) - gusset_x) / 1.4)**2) * np.clip((py - 46.0) / 12.0, 0.0, 1.0)
    bag_rgb = bag_rgb * (1.0 - 0.14 * gusset[..., None])
    composite(canvas, bag_rgb, cov(bag_d))

    # 3. Clean dark charcoal top fold / cuff trim with handle slot slits (no grommets)
    cuff_d = np.maximum(bag_d, py - 45.0)
    cuff_rgb = shade_machined(
        cuff_d,
        bevel=2.8,
        top_col='#525b65',
        bot_col='#353c44',
        py=py,
        y0=32.0,
        y1=45.0,
        highlight_col='#9aa5b1',
        rim_dark_col='#1d2228',
        spec_strength=0.20,
        top_rim_gain=0.45,
        outer_dark=0.50,
        grain=0.005,
        rng=rng
    )
    composite(canvas, cuff_rgb, cov(cuff_d))

    # Subtle seam line under cuff
    seam_d = np.maximum(bag_d + 1.5, np.abs(py - 45.4) - 0.65)
    composite(canvas, np.broadcast_to(hexa('#282f37'), (n, n, 3)), cov(seam_d) * 0.75)

    # Small recessed horizontal handle slots in the cuff where the blue handle enters
    for sx in (45.0, 83.0):
        slot_d = sd_rrect(px, py, sx - 6.0, 36.8, sx + 6.0, 41.2, 2.0)
        composite(canvas, np.broadcast_to(hexa('#1c2228'), (n, n, 3)), cov(slot_d))
        # Blue handle emerging slightly down into slot edge
        stub_d = sd_rrect(px, py, sx - 4.2, 35.5, sx + 4.2, 39.2, 1.5)
        composite(canvas, np.broadcast_to(hexa('#166fd4'), (n, n, 3)), cov(np.maximum(slot_d + 0.4, stub_d)))

    # 4. Recessed dark-graphite well (exact same cavity treatment as shaders.bmp)
    well_d = sd_rrect(px, py, 39.0, 56.5, 89.0, 106.5, 8.5)
    well_rgb = shade_machined(
        well_d,
        bevel=1.8,
        top_col='#2c333b',
        bot_col='#39414a',
        py=py,
        y0=56.5,
        y1=106.5,
        highlight_col='#5b646f',
        rim_dark_col='#1b2026',
        spec_strength=0.06,
        top_rim_gain=0.15,
        outer_dark=0.45,
        grain=0.004,
        rng=rng
    )
    composite(canvas, well_rgb, cov(well_d))
    shade_recess_shadow(canvas, well_d, depth=3.2, strength=0.45)

    # 5. Four 2x2 medium royal-blue rounded tiles matching shaders.bmp
    tiles = [
        (44.5, 62.0, 61.5, 79.0),
        (66.5, 62.0, 83.5, 79.0),
        (44.5, 84.0, 61.5, 101.0),
        (66.5, 84.0, 83.5, 101.0),
    ]
    for x0, y0, x1, y1 in tiles:
        td = sd_rrect(px, py, x0, y0, x1, y1, 3.6)
        trgb = shade_machined(
            td,
            bevel=2.3,
            top_col='#1d84ec',
            bot_col='#0c5dc2',
            py=py,
            y0=y0,
            y1=y1,
            highlight_col='#8fd1ff',
            rim_dark_col='#083876',
            spec_strength=0.35,
            top_rim_gain=0.65,
            outer_dark=0.52,
            grain=0.004,
            rng=rng
        )
        composite(canvas, trgb, cov(td))

    return fit_to_canvas(finish_canvas(canvas, SIZE, ss), FIT_SIZE, SIZE)


# ---------------------------------------------------------------------------
# 2. Calculator app icon (apps/calculator/icon.png)
# ---------------------------------------------------------------------------


def render_calculator():
    out_size = 256
    ss = 3
    n = out_size * ss
    # Work in normalized 0..128 design coordinates
    axis = (np.arange(n, dtype=np.float32) + 0.5) / n * 128.0
    px, py = np.meshgrid(axis, axis)
    cov = lambda d: np.clip(0.5 - d * (n / 128.0), 0.0, 1.0)
    rng = np.random.default_rng(202)
    canvas = np.zeros((n, n, 4), dtype=np.float32)

    # 1. Brushed satin silver rounded-rectangle body (matches display.bmp / controls.bmp)
    body_d = sd_rrect(px, py, 16.0, 8.0, 112.0, 120.0, 13.0)
    body_rgb = shade_machined(
        body_d,
        bevel=3.6,
        top_col='#d6dde5',
        bot_col='#9ea7b2',
        py=py,
        y0=8.0,
        y1=120.0,
        highlight_col='#ffffff',
        rim_dark_col='#2c333b',
        spec_strength=0.22,
        top_rim_gain=0.55,
        outer_dark=0.58,
        grain=0.007,
        rng=rng
    )
    composite(canvas, body_rgb, cov(body_d))

    # 2. Recessed dark charcoal screen bezel (like display.bmp)
    bezel_d = sd_rrect(px, py, 24.5, 16.5, 103.5, 48.0, 7.5)
    bezel_rgb = shade_machined(
        bezel_d,
        bevel=1.8,
        top_col='#2a3038',
        bot_col='#3a424b',
        py=py,
        y0=16.5,
        y1=48.0,
        highlight_col='#5e6772',
        rim_dark_col='#191e23',
        spec_strength=0.08,
        top_rim_gain=0.20,
        outer_dark=0.45,
        grain=0.004,
        rng=rng
    )
    composite(canvas, bezel_rgb, cov(bezel_d))
    shade_recess_shadow(canvas, bezel_d, depth=2.6, strength=0.45)

    # 3. Medium royal-blue display screen inside bezel (exact display.bmp screen blue)
    scr_d = sd_rrect(px, py, 27.5, 19.5, 100.5, 45.0, 5.2)
    scr_rgb = shade_machined(
        scr_d,
        bevel=2.0,
        top_col='#2088ee',
        bot_col='#0d5fc4',
        py=py,
        y0=19.5,
        y1=45.0,
        highlight_col='#8cd0ff',
        rim_dark_col='#083978',
        spec_strength=0.34,
        top_rim_gain=0.58,
        outer_dark=0.48,
        grain=0.003,
        rng=rng
    )
    composite(canvas, scr_rgb, cov(scr_d))

    # Crisp pale-blue display expression & readout bars (right-aligned, no text)
    bar_top = sd_rrect(px, py, 64.0, 24.8, 94.5, 28.5, 1.8)
    bar_bot = sd_rrect(px, py, 50.0, 32.5, 94.5, 39.2, 2.4)
    for bd, alpha_bar in ((bar_top, 0.55), (bar_bot, 0.92)):
        bar_rgb = shade_machined(
            bd,
            bevel=0.8,
            top_col='#eff7ff',
            bot_col='#cbe5fc',
            py=py,
            y0=24.0,
            y1=40.0,
            highlight_col='#ffffff',
            rim_dark_col='#7bb8ee',
            spec_strength=0.10,
            top_rim_gain=0.20,
            outer_dark=0.15,
            grain=0.0,
            rng=rng
        )
        composite(canvas, bar_rgb, cov(bd) * alpha_bar)

    # 4. Recessed dark keypad bay + 4x3 tactile hardware keys
    # Left 3x3 keys: matte dark charcoal-graphite (like controls.bmp D-pad)
    # Right column: top 2 operator keys in brushed titanium-slate, bottom tall `=` key in royal blue!
    cols_x = [24.5, 44.5, 64.5, 84.5]
    kw = 17.5
    rows_y = [55.0, 74.5, 94.0]
    kh = 16.5

    for r_idx, y0 in enumerate(rows_y):
        for c_idx, x0 in enumerate(cols_x):
            if c_idx == 3 and r_idx == 2:
                continue  # drawn as tall `=` key spanning rows 1..2 or prominent bottom key
            if c_idx == 3 and r_idx == 1:
                # Tall vertical royal-blue `=` key spanning bottom two rows (iconic calculator key)
                kd = sd_rrect(px, py, x0, y0, x0 + kw, rows_y[2] + kh, 4.2)
                krgb = shade_machined(
                    kd,
                    bevel=2.3,
                    top_col='#2289ee',
                    bot_col='#0c5dc2',
                    py=py,
                    y0=y0,
                    y1=rows_y[2] + kh,
                    highlight_col='#92d4ff',
                    rim_dark_col='#083876',
                    spec_strength=0.38,
                    top_rim_gain=0.62,
                    outer_dark=0.52,
                    grain=0.004,
                    rng=rng
                )
                composite(canvas, krgb, cov(kd))
                continue

            kd = sd_rrect(px, py, x0, y0, x0 + kw, y0 + kh, 4.2)
            if c_idx == 3:
                # Top-right operator key: cool slate-silver
                krgb = shade_machined(
                    kd,
                    bevel=2.2,
                    top_col='#6d7782',
                    bot_col='#4d5660',
                    py=py,
                    y0=y0,
                    y1=y0 + kh,
                    highlight_col='#aeb8c2',
                    rim_dark_col='#252b32',
                    spec_strength=0.25,
                    top_rim_gain=0.50,
                    outer_dark=0.50,
                    grain=0.004,
                    rng=rng
                )
            else:
                # Number/function keys: crisp dark charcoal-graphite (exact controls.bmp D-pad tone)
                krgb = shade_machined(
                    kd,
                    bevel=2.2,
                    top_col='#4b535c',
                    bot_col='#333940',
                    py=py,
                    y0=y0,
                    y1=y0 + kh,
                    highlight_col='#7e8893',
                    rim_dark_col='#1d2227',
                    spec_strength=0.22,
                    top_rim_gain=0.48,
                    outer_dark=0.52,
                    grain=0.005,
                    rng=rng
                )
            composite(canvas, krgb, cov(kd))

    return fit_to_canvas(finish_canvas(canvas, out_size, ss), fit_size=232, canvas_size=out_size)


# ---------------------------------------------------------------------------
# 3. Apps system icon (assets/systems/apps.bmp)
# ---------------------------------------------------------------------------


def sd_round_box_3d(p, b, r):
    q = np.abs(p) - b
    return (
        np.linalg.norm(np.maximum(q, 0.0), axis=-1) +
        np.minimum(np.maximum(q[..., 0], np.maximum(q[..., 1], q[..., 2])), 0.0) - r
    )


def rot_x(p, angle):
    c, s = np.cos(angle), np.sin(angle)
    y = p[..., 1] * c - p[..., 2] * s
    z = p[..., 1] * s + p[..., 2] * c
    return np.stack([p[..., 0], y, z], axis=-1)


def rot_y(p, angle):
    c, s = np.cos(angle), np.sin(angle)
    x = p[..., 0] * c + p[..., 2] * s
    z = -p[..., 0] * s + p[..., 2] * c
    return np.stack([x, p[..., 1], z], axis=-1)


def rot_z(p, angle):
    c, s = np.cos(angle), np.sin(angle)
    x = p[..., 0] * c - p[..., 1] * s
    y = p[..., 0] * s + p[..., 1] * c
    return np.stack([x, y, p[..., 2]], axis=-1)


def tile_sdf_and_mat(p, center, rx=0.0, ry=0.0, rz=0.0, mat_base=1):
    """Sleek, thin precision-machined DS-era hardware tile with tight chamfer and dark glass screen."""
    q = p - center
    if ry != 0.0:
        q = rot_y(q, ry)
    if rx != 0.0:
        q = rot_x(q, rx)
    if rz != 0.0:
        q = rot_z(q, rz)

    # Thin sleek plaque: width ~0.92, thickness ~0.13, depth ~0.92, tight bevel r=0.032
    d_body = sd_round_box_3d(q, np.array([0.425, 0.034, 0.425], dtype=np.float32), 0.032)

    # Subtle recessed screen cavity on top
    q_cut = q - np.array([0.0, 0.068, 0.0], dtype=np.float32)
    d_cut = sd_round_box_3d(q_cut, np.array([0.315, 0.018, 0.315], dtype=np.float32), 0.022)
    k = 0.008
    h = np.clip(0.5 - 0.5 * (d_body + d_cut) / k, 0.0, 1.0)
    d_chassis = np.maximum(d_body, -d_cut) + k * h * (1.0 - h)

    # Sleek flush dark glass screen sitting inside the recess (top = 0.044 + 0.012 = 0.056)
    q_glass = q - np.array([0.0, 0.044, 0.0], dtype=np.float32)
    d_glass = sd_round_box_3d(q_glass, np.array([0.305, 0.006, 0.305], dtype=np.float32), 0.012)

    d = np.minimum(d_chassis, d_glass)
    mat = np.where(d_glass <= d_chassis, mat_base + 10, mat_base)
    return d, mat


def apps_scene_sdf(p):
    """Precision brushed-silver/graphite base tray with four sleek app tiles, upper-right lifted."""
    # Slim precision base tray (gives a real DS-hardware docking silhouette)
    tray_body = sd_round_box_3d(
        p - np.array([0.0, -0.02, 0.0], dtype=np.float32),
        np.array([1.05, 0.035, 1.05], dtype=np.float32),
        0.045,
    )
    # Recessed dark dock well on top of tray
    tray_cut = sd_round_box_3d(
        p - np.array([0.0, 0.050, 0.0], dtype=np.float32),
        np.array([0.96, 0.022, 0.96], dtype=np.float32),
        0.032,
    )
    k = 0.008
    h = np.clip(0.5 - 0.5 * (tray_body + tray_cut) / k, 0.0, 1.0)
    d_tray = np.maximum(tray_body, -tray_cut) + k * h * (1.0 - h)

    d_min = d_tray
    mat_min = np.full(p.shape[:-1], 5, dtype=np.int32)  # 5 = brushed silver tray

    # Dark inner dock floor
    d_floor = sd_round_box_3d(
        p - np.array([0.0, 0.020, 0.0], dtype=np.float32),
        np.array([0.95, 0.010, 0.95], dtype=np.float32),
        0.025,
    )
    closer_fl = d_floor < d_min
    d_min = np.where(closer_fl, d_floor, d_min)
    mat_min = np.where(closer_fl, 6, mat_min)

    # Four sleek app tiles in 2x2 grid: 3 seated cleanly in the tray, upper-right royal-blue lifted & tilted
    tiles = [
        (np.array([-0.48, 0.088, 0.48], dtype=np.float32), 0.0, 0.0, 0.0, 1),  # front-left: satin silver
        (np.array([0.48, 0.088, 0.48], dtype=np.float32), 0.0, 0.0, 0.0, 2),  # front-right: dark graphite
        (np.array([-0.48, 0.088, -0.48], dtype=np.float32), 0.0, 0.0, 0.0, 2),  # back-left: dark graphite
        (np.array([0.50, 0.42, -0.46], dtype=np.float32), -0.22, -0.10, 0.12, 3),  # lifted royal-blue hero tile
    ]
    for center, rx, ry, rz, mat_id in tiles:
        d, m = tile_sdf_and_mat(p, center, rx, ry, rz, mat_id)
        closer = d < d_min
        d_min = np.where(closer, d, d_min)
        mat_min = np.where(closer, m, mat_min)
    return d_min, mat_min


def apps_dist_only(p):
    d, _ = apps_scene_sdf(p)
    return d


def estimate_normal(p):
    e = 0.0020
    dx = apps_dist_only(p + np.array([e, 0, 0], dtype=np.float32)
                        ) - apps_dist_only(p - np.array([e, 0, 0], dtype=np.float32))
    dy = apps_dist_only(p + np.array([0, e, 0], dtype=np.float32)
                        ) - apps_dist_only(p - np.array([0, e, 0], dtype=np.float32))
    dz = apps_dist_only(p + np.array([0, 0, e], dtype=np.float32)
                        ) - apps_dist_only(p - np.array([0, 0, e], dtype=np.float32))
    n = np.stack([dx, dy, dz], axis=-1)
    return n / (np.linalg.norm(n, axis=-1, keepdims=True) + 1e-8)


def soft_shadow(ro, rd, t_min=0.03, t_max=3.2, k=7.5):
    res = np.ones(ro.shape[:-1], dtype=np.float32)
    t = np.full(ro.shape[:-1], t_min, dtype=np.float32)
    for _ in range(22):
        h = apps_dist_only(ro + rd * t[..., None])
        res = np.minimum(res, k * np.maximum(h, 0.0) / np.maximum(t, 1e-4))
        t = np.minimum(t + np.clip(h, 0.018, 0.25), t_max)
    return np.clip(res, 0.0, 1.0)


def ambient_occlusion(p, n):
    occ = np.zeros(p.shape[:-1], dtype=np.float32)
    sca = 1.0
    for i in range(5):
        h = 0.02 + 0.055 * i
        d = apps_dist_only(p + n * h)
        occ += (h - d) * sca
        sca *= 0.65
    return np.clip(1.0 - 1.65 * occ, 0.22, 1.0)


def render_apps():
    res = 512  # 4x supersampling -> 128x128
    aspect = (np.arange(res, dtype=np.float32) + 0.5) / res * 2.0 - 1.0
    u, v = np.meshgrid(aspect, -aspect)

    # Classic studio 3/4 camera matching nds.bmp / snes.bmp / homebrew.bmp
    cam_pos = np.array([-1.25, 2.65, 3.35], dtype=np.float32)
    target = np.array([0.02, 0.18, -0.02], dtype=np.float32)
    forward = target - cam_pos
    forward /= np.linalg.norm(forward)
    right = np.cross(forward, np.array([0.0, 1.0, 0.0], dtype=np.float32))
    right /= np.linalg.norm(right)
    up = np.cross(right, forward)

    fov = 0.45
    rd = forward[None, None, :] + fov * (u[..., None] * right[None, None, :] + v[..., None] * up[None, None, :])
    rd /= np.linalg.norm(rd, axis=-1, keepdims=True)
    ro = np.broadcast_to(cam_pos, rd.shape).copy()

    t = np.zeros((res, res), dtype=np.float32)
    hit = np.zeros((res, res), dtype=bool)
    min_d = np.full((res, res), 1e5, dtype=np.float32)
    t_at_min = np.zeros((res, res), dtype=np.float32)

    for _ in range(60):
        p = ro + rd * t[..., None]
        d = apps_dist_only(p)
        newly_closer = d < min_d
        min_d = np.where(newly_closer, d, min_d)
        t_at_min = np.where(newly_closer, t, t_at_min)
        newly_hit = (~hit) & (d < 0.0012)
        hit |= newly_hit
        step = np.where(hit | (t > 8.0), 0.0, d * 0.90)
        t += step

    p_hit = ro + rd * t[..., None]
    _, mat = apps_scene_sdf(p_hit)
    n = estimate_normal(p_hit)

    rng = np.random.default_rng(303)
    albedo = np.zeros((res, res, 3), dtype=np.float32)
    spec_str = np.zeros((res, res), dtype=np.float32)
    spec_pow = np.full((res, res), 28.0, dtype=np.float32)

    m_silver = mat == 1
    m_graph = mat == 2
    m_blue = mat == 3
    m_tray = mat == 5
    m_floor = mat == 6
    m_glass_dark = (mat == 11) | (mat == 12)
    m_glass_blue = mat == 13

    albedo[m_silver] = srgb_to_linear(hexa('#d2dae2'))
    spec_str[m_silver] = 0.24
    spec_pow[m_silver] = 36.0

    albedo[m_graph] = srgb_to_linear(hexa('#454e58'))
    spec_str[m_graph] = 0.20
    spec_pow[m_graph] = 30.0

    albedo[m_blue] = srgb_to_linear(hexa('#1c7ce0'))
    spec_str[m_blue] = 0.30
    spec_pow[m_blue] = 40.0

    albedo[m_tray] = srgb_to_linear(hexa('#bcc5cf'))
    spec_str[m_tray] = 0.22
    spec_pow[m_tray] = 32.0

    albedo[m_floor] = srgb_to_linear(hexa('#242b33'))
    spec_str[m_floor] = 0.06
    spec_pow[m_floor] = 16.0

    albedo[m_glass_dark] = srgb_to_linear(hexa('#161d26'))
    spec_str[m_glass_dark] = 0.34
    spec_pow[m_glass_dark] = 95.0

    albedo[m_glass_blue] = srgb_to_linear(hexa('#102640'))
    spec_str[m_glass_blue] = 0.40
    spec_pow[m_glass_blue] = 105.0

    # Subtle matte plastic / brushed metal texture
    grain = rng.normal(0.0, 0.005, size=(res, res, 1)).astype(np.float32)
    albedo = np.where((m_silver | m_graph | m_blue | m_tray)[..., None], np.clip(albedo + grain, 0.005, 1.0), albedo)

    key_dir = np.array([-0.48, 0.80, 0.44], dtype=np.float32)
    key_dir /= np.linalg.norm(key_dir)
    fill_dir = np.array([0.62, 0.36, 0.64], dtype=np.float32)
    fill_dir /= np.linalg.norm(fill_dir)
    rim_dir = np.array([0.30, 0.46, -0.83], dtype=np.float32)
    rim_dir /= np.linalg.norm(rim_dir)

    view_dir = -rd
    ndotl_key = np.clip(np.sum(n * key_dir, axis=-1), 0.0, 1.0)
    ndotl_fill = np.clip(np.sum(n * fill_dir, axis=-1), 0.0, 1.0)
    ndotl_rim = np.clip(np.sum(n * rim_dir, axis=-1), 0.0, 1.0)

    sh = np.where(hit, soft_shadow(p_hit + n * 0.006, key_dir), 1.0)
    ao = np.where(hit, ambient_occlusion(p_hit, n), 1.0)

    half_key = key_dir + view_dir
    half_key /= np.linalg.norm(half_key, axis=-1, keepdims=True)
    spec_key = np.power(np.clip(np.sum(n * half_key, axis=-1), 0.0, 1.0), spec_pow) * spec_str * sh

    refl = 2.0 * np.sum(n * view_dir, axis=-1, keepdims=True) * n - view_dir
    studio_band = np.clip((refl[..., 1] * 0.65 - refl[..., 0] * 0.65 + 0.12) * 2.2, 0.0, 1.0)
    fresnel = np.power(1.0 - np.clip(np.sum(n * view_dir, axis=-1), 0.0, 1.0), 3.4)
    glass_mask = m_glass_dark | m_glass_blue
    glass_refl = np.where(glass_mask, (0.004 + 0.016 * studio_band + 0.036 * fresnel), 0.0)

    amb = 0.25 * ao * (0.85 + 0.15 * n[..., 1])
    diffuse = 0.82 * ndotl_key * sh + 0.28 * ndotl_fill * ao
    rim = 0.14 * ndotl_rim * (0.35 + 0.65 * fresnel) * ao

    col_lin = albedo * (amb + diffuse)[..., None] + (spec_key + glass_refl + rim)[..., None]
    col_srgb = linear_to_srgb(col_lin)

    pixel_world = 2.0 * fov * t_at_min / res
    alpha = np.where(hit, 1.0, np.clip(1.0 - min_d / np.maximum(pixel_world * 1.25, 1e-4), 0.0, 1.0))

    rgba = np.dstack([np.clip(col_srgb, 0.0, 255.0), np.clip(alpha * 255.0, 0.0, 255.0)]).round().astype(np.uint8)
    return fit_to_canvas(rgba, FIT_SIZE, SIZE)


def write_comparison_sheet(out_path, store_rgba, apps_rgba, calc_rgba):
    """Side-by-side comparison against existing launcher icons on light and dark backgrounds."""
    samples = [
        ('games', Image.open(ROOT / 'assets/icons/games.bmp').convert('RGBA')),
        ('shaders', Image.open(ROOT / 'assets/icons/shaders.bmp').convert('RGBA')),
        ('controls', Image.open(ROOT / 'assets/icons/controls.bmp').convert('RGBA')),
        ('display', Image.open(ROOT / 'assets/icons/display.bmp').convert('RGBA')),
        ('store (new)', Image.fromarray(store_rgba)),
        ('calc (new)', Image.fromarray(calc_rgba).resize((128, 128), Image.Resampling.LANCZOS)),
        ('nds', Image.open(ROOT / 'assets/systems/nds.bmp').convert('RGBA')),
        ('homebrew', Image.open(ROOT / 'assets/systems/homebrew.bmp').convert('RGBA')),
        ('apps (new)', Image.fromarray(apps_rgba)),
    ]
    cell = 160
    pad = 16
    w = len(samples) * cell + pad * 2
    h = cell * 2 + pad * 3
    sheet = Image.new('RGB', (w, h), (0xe8, 0xed, 0xf2))
    for row_idx, bg in enumerate(((0xf2, 0xf5, 0xf8), (0x16, 0x1e, 0x26))):
        y0 = pad + row_idx * (cell + pad)
        row_bg = Image.new('RGBA', (len(samples) * cell, cell), bg + (255,))
        sheet.paste(row_bg.convert('RGB'), (pad, y0))
        for col_idx, (_, img) in enumerate(samples):
            tile = Image.new('RGBA', (cell, cell), bg + (255,))
            tile.alpha_composite(img, ((cell - img.width) // 2, (cell - img.height) // 2))
            sheet.paste(tile.convert('RGB'), (pad + col_idx * cell, y0))
    out_path.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(out_path)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--png-dir', type=Path, help='also write preview sheet for side-by-side comparison')
    args = parser.parse_args()

    store_rgba = render_store()
    write_bmp(STORE_OUT, store_rgba)
    print(STORE_OUT.relative_to(ROOT))

    apps_rgba = render_apps()
    write_bmp(APPS_OUT, apps_rgba)
    print(APPS_OUT.relative_to(ROOT))

    calc_rgba = render_calculator()
    CALC_OUT.parent.mkdir(parents=True, exist_ok=True)
    Image.fromarray(calc_rgba).save(CALC_OUT)
    print(CALC_OUT.relative_to(ROOT))

    if args.png_dir:
        write_comparison_sheet(args.png_dir / 'comparison-sheet.png', store_rgba, apps_rgba, calc_rgba)


if __name__ == '__main__':
    main()
