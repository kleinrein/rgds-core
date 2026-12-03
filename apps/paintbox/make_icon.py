#!/usr/bin/env python3
"""Draw apps/paintbox/icon.png (256 x 256, alpha): a painter's palette, white with a graphite edge and its thumb
hole, five glossy blobs of paint round its rim (red, yellow, green, blue and pink, with a rainbow swirl in the
middle), and a brush with a blue glass handle lying across it, its tip wet with red.

The store apps' icons are one family with Home's own drawn icons (tools/build_app_icons.py, whose primitives they
use, on the same 128-unit grid): one object, front-facing and centred inside the 116-unit optical bound, lit from
above (top-to-bottom gradients, a restrained gloss on the upper part, the drop shadow below), silver or white bodies
with a 3-unit graphite edge, medium-blue glass for the accent, no text and no enclosing tile. Here the paint is the
meaning, so it brings its colours.

    python3 apps/paintbox/make_icon.py [OUTPUT]
"""
from pathlib import Path
import struct
import sys
import zlib

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools'))
import build_app_icons as home  # noqa: E402
import build_pictochat_icon as kit  # noqa: E402
from build_app_icons import finish, gloss  # noqa: E402
from build_pictochat_icon import paint, stroke  # noqa: E402

# Drawn on Home's 128-unit grid, rendered at twice its size: the Apps shelf shows an app's cover large.
SCALE = 2
kit.SIZE = home.SIZE = 128 * SCALE


def grid():
    px, py = kit.grid()
    return px / SCALE, py / SCALE


def cover(distance):
    return kit.cover(distance * SCALE)


def shade(canvas, shape, dx=1, dy=5, alpha=.26):
    """Home's drop shadow (build_app_icons.shade), its offset and softness measured on the 128-unit grid."""
    step = SCALE * kit.SUPER
    shadow = kit.blur(cover(np.roll(np.roll(shape, int(dy * step), 0), int(dx * step), 1)), radius=3 * SCALE) * alpha
    canvas[..., :3] = canvas[..., :3] * (1 - shadow[..., None]) + kit.hexa('#16202b') * shadow[..., None]
    canvas[..., 3:] = canvas[..., 3:] * (1 - shadow[..., None]) + shadow[..., None]


def ellipse(px, py, cx, cy, rx, ry, angle=0.0):
    """About the signed distance to a turned ellipse (exact on its edge, which is all the coverage needs)."""
    c, s = np.cos(angle), np.sin(angle)
    u, v = (px - cx) * c + (py - cy) * s, -(px - cx) * s + (py - cy) * c
    k = np.hypot(u / rx, v / ry)
    g = np.hypot(u / rx**2, v / ry**2)
    return (k * k - 1) / (2 * np.maximum(g, 1e-6))


def circle(px, py, cx, cy, r):
    return np.hypot(px - cx, py - cy) - r


def blob(px, py, cx, cy, r, seed):
    """A dollop of paint: a circle with two soft lobes, never quite round."""
    rng = np.random.default_rng(seed)
    d = circle(px, py, cx, cy, r)
    for _ in range(2):
        a = rng.uniform(0, 2 * np.pi)
        lobe = circle(px, py, cx + np.cos(a) * r * .55, cy + np.sin(a) * r * .55, r * .62)
        k = 2.5  # a smooth union, so the lobes swell out of the dollop
        h = np.clip(.5 + .5 * (lobe - d) / k, 0, 1)
        d = lobe * (1 - h) + d * h - k * h * (1 - h)
    return d


def render():
    px, py = grid()
    canvas = np.zeros(px.shape + (4,))

    # The palette: a broad tilted oval, a bite out of its lower left (where the thumb holds it) and the thumb hole.
    body = ellipse(px, py, 62, 64, 54, 44, -.18)
    bite = circle(px, py, 18, 98, 17)
    hole = circle(px, py, 38, 82, 7.5)
    shape = np.maximum(np.maximum(body, -bite), -hole)
    shade(canvas, shape)
    paint(canvas, cover(shape), '#2f3a45', '#1f2831', py, 18, 110)
    paint(canvas, cover(shape + 3), '#ffffff', '#d6dee7', py, 22, 108)

    # Paint round the rim, each blob with its darker edge, its body and a glint.
    blobs = [
        ((34, 50), 9.5, '#ff6b6f', '#d92f3a'), ((54, 35), 9, '#ffe27a', '#f2b51c'), ((77, 33), 9, '#7fe08f', '#2f9e4f'),
        ((98, 42), 9, '#7fb4ff', '#2f63d9'), ((104, 64), 8.5, '#ffb3d1', '#e0669b')
    ]
    for k, ((cx, cy), r, top, bottom) in enumerate(blobs):
        d = blob(px, py, cx, cy, r, k + 3)
        shade(canvas, d, 0, 2, .2)
        paint(canvas, cover(d), bottom, bottom, py, 0, 1)
        paint(canvas, cover(d + 1.6), top, bottom, py, cy - r, cy + r)
        paint(canvas, cover(circle(px, py, cx - r * .35, cy - r * .38, r * .22)), '#ffffff', '#ffffff', py, 0, 1)

    # A rainbow swirl mixed in the middle.
    angle = np.arctan2(py - 66, px - 66)
    swirl = np.abs(np.hypot(px - 66, py - 66) - (8 + (angle + np.pi) * 2.2)) - 2.2
    swirl = np.maximum(swirl, np.hypot(px - 66, py - 66) - 22)
    hue = (angle + np.pi) / (2 * np.pi)
    rainbow = np.stack(
        [
            np.clip(np.abs(hue * 6 - 3) - 1, 0, 1),
            np.clip(2 - np.abs(hue * 6 - 2), 0, 1),
            np.clip(2 - np.abs(hue * 6 - 4), 0, 1)
        ], -1
    ) * 235 + 10
    m = cover(swirl)[..., None]
    canvas[..., :3] = canvas[..., :3] * (1 - m) + rainbow * m
    canvas[..., 3:] = canvas[..., 3:] * (1 - m) + m

    # The brush, lying across from the lower right: blue glass handle, silver ferrule, a red wet tip.
    tip, neck, end = (60, 78), (75, 91), (115, 118)
    handle = stroke(px, py, [(80, 95), end], 9)
    ferrule = stroke(px, py, [neck, (82, 97)], 10)
    bristles = np.minimum(stroke(px, py, [(63, 81), neck], 9), circle(px, py, tip[0] + 1.5, tip[1] + 1.5, 3.2))
    whole = np.minimum(np.minimum(handle, ferrule), bristles)
    shade(canvas, whole, 2, 4, .28)
    paint(canvas, cover(handle), '#123f78', '#0d2f5c', py, 90, 120)
    paint(canvas, cover(handle + 2.2), '#6bb8f7', '#1f6fc9', py, 90, 120)
    paint(canvas, cover(stroke(px, py, [(84, 96), (110, 112)], 1.6)), '#cfe8ff', '#cfe8ff', py, 0, 1)
    paint(canvas, cover(ferrule), '#2f3a45', '#1f2831', py, 86, 100)
    paint(canvas, cover(ferrule + 2), '#f4f7fa', '#9aa6b2', py, 86, 100)
    paint(canvas, cover(bristles), '#7a1f27', '#5c141b', py, 74, 92)
    paint(canvas, cover(bristles + 1.8), '#ff6b6f', '#d92f3a', py, 74, 92)
    paint(canvas, cover(circle(px, py, 66, 82, 1.4)), '#ffffff', '#ffffff', py, 0, 1)

    gloss(canvas, cover(shape + 3) * np.clip((52 - py) / 36, 0, 1) * (cover(shape + 3) > .5), .12)
    return finish(canvas)


def write_png(path, rgba):
    height, width = rgba.shape[:2]
    raw = b''.join(b'\0' + row.tobytes() for row in rgba)

    def chunk(kind, body):
        return struct.pack('>I', len(body)) + kind + body + struct.pack('>I', zlib.crc32(kind + body) & 0xffffffff)

    Path(path).write_bytes(
        b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0)) +
        chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b'')
    )


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent / 'icon.png'
    write_png(out, render())
    print(out)


if __name__ == '__main__':
    main()
