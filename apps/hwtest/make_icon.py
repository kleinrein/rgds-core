#!/usr/bin/env python3
"""Draw apps/hwtest/icon.png (256 x 256, alpha): the handheld opened, test colour bars on the upper screen,
a touch target on the blue lower screen, the D-pad and buttons beside it.

The store apps' icons are one family with Home's own drawn icons (tools/build_app_icons.py, whose primitives they
use, on the same 128-unit grid): one object, front-facing and centred inside the 116-unit optical bound, lit from
above (top-to-bottom gradients, a restrained gloss on the upper part, the drop shadow below), silver or white bodies
with a 3-unit graphite edge, medium-blue glass for the accent, no text and no enclosing tile. A second colour only
where the meaning needs it.

    python3 apps/hwtest/make_icon.py [OUTPUT]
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
from build_pictochat_icon import paint, rrect, stroke  # noqa: E402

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


BARS = ('#eef2f6', '#f1cf4a', '#4cc6de', '#52bb6c', '#cf5fc2', '#df5450', '#3a78db')


def render():
    px, py = grid()
    canvas = np.zeros(px.shape + (4,))
    upper, lower = rrect(px, py, 14, 7, 114, 62, 11), rrect(px, py, 14, 66, 114, 117, 11)
    hinge = rrect(px, py, 24, 56, 104, 72, 5)
    shade(canvas, np.minimum(np.minimum(upper, lower), hinge))
    paint(canvas, cover(hinge), '#2f3a45', '#1f2831', py, 56, 72)
    paint(canvas, cover(hinge + 2.5), '#6d7885', '#3d4853', py, 56, 72)
    for half, y0, y1 in ((upper, 7, 62), (lower, 66, 117)):
        paint(canvas, cover(half), '#55616d', '#2f3a45', py, y0, y1)
        paint(canvas, cover(half + 3), '#eef2f6', '#b3bec9', py, y0, y1)
    # The upper screen: colour bars over a grey ramp, in a graphite bezel.
    x0, x1, y0, y1 = 33, 95, 14, 55
    paint(canvas, cover(rrect(px, py, x0 - 3, y0 - 3, x1 + 3, y1 + 3, 5)), '#2f3a45', '#1f2831', py, y0, y1)
    screen = rrect(px, py, x0, y0, x1, y1, 2)
    step = (x1 - x0) / len(BARS)
    for k, colour in enumerate(BARS):
        bar = np.maximum(screen, np.maximum(x0 + k * step - px, px - (x0 + (k + 1) * step)))
        paint(canvas, cover(np.maximum(bar, py - 44)), colour, colour, py, 0, 1)
    for k, colour in enumerate(('#1f2831', '#55616d', '#a9b5c1', '#ffffff')):
        q = (x1 - x0) / 4
        cell = np.maximum(screen, np.maximum(x0 + k * q - px, px - (x0 + (k + 1) * q)))
        paint(canvas, cover(np.maximum(cell, 44 - py)), colour, colour, py, 0, 1)
    gloss(canvas, cover(screen) * np.clip((36 - py) / 22, 0, 1), .22)
    # The lower screen: blue glass, a white touch target on it.
    screen = rrect(px, py, 44, 75, 84, 108, 3)
    paint(canvas, cover(screen + -2.5), '#2f3a45', '#1f2831', py, 72, 111)
    paint(canvas, cover(screen), '#55adf5', '#1f6fc9', py, 75, 108)
    ring = np.abs(np.hypot(px - 64, py - 91.5) - 7.5) - 1.4
    cross = np.minimum(stroke(px, py, [(64, 81.5), (64, 101.5)], 2.6), stroke(px, py, [(52, 91.5), (76, 91.5)], 2.6))
    paint(canvas, cover(np.minimum(ring, cross)), '#ffffff', '#e4f1fd', py, 81, 102)
    gloss(canvas, cover(screen) * np.clip((89 - py) / 14, 0, 1), .25)
    # D-pad on the left, four buttons on the right.
    pad = np.minimum(rrect(px, py, 21, 87.5, 39, 95.5, 2), rrect(px, py, 26, 82.5, 34, 100.5, 2))
    paint(canvas, cover(pad), '#2f3a45', '#1f2831', py, 82, 101)
    paint(canvas, cover(pad + 1.4), '#5d6874', '#3a4652', py, 82, 101)
    for bx, by in ((99, 84.5), (106, 91.5), (99, 98.5), (92, 91.5)):
        button = np.hypot(px - bx, py - by) - 4
        paint(canvas, cover(button), '#123f78', '#0d2f5c', py, by - 4, by + 4)
        paint(canvas, cover(button + 1.3), '#55adf5', '#1f6fc9', py, by - 4, by + 4)
    gloss(canvas, cover(upper + 3) * np.clip((22 - py) / 14, 0, 1), .3)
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
