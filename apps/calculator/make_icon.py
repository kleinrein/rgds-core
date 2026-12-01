#!/usr/bin/env python3
"""Draw apps/calculator/icon.png (256 x 256, alpha): a silver calculator, a blue glass display, graphite keys and
one tall blue key.

The store apps' icons are one family with Home's own drawn icons (tools/build_app_icons.py, whose primitives they
use, on the same 128-unit grid): one object, front-facing and centred inside the 116-unit optical bound, lit from
above (top-to-bottom gradients, a restrained gloss on the upper part, the drop shadow below), silver or white bodies
with a 3-unit graphite edge, medium-blue glass for the accent, no text and no enclosing tile. A second colour only
where the meaning needs it.

    python3 apps/calculator/make_icon.py [OUTPUT]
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
from build_pictochat_icon import paint, rrect  # noqa: E402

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


def render():
    px, py = grid()
    canvas = np.zeros(px.shape + (4,))
    body = rrect(px, py, 20, 7, 108, 117, 14)
    shade(canvas, body)
    paint(canvas, cover(body), '#55616d', '#2f3a45', py, 7, 117)
    paint(canvas, cover(body + 3), '#eef2f6', '#b3bec9', py, 7, 117)
    gloss(canvas, cover(rrect(px, py, 24, 10, 104, 60, 11)) * np.clip((60 - py) / 40, 0, 1), .3)
    # The display: blue glass, the figures as one bright bar set to the right.
    display = rrect(px, py, 30, 16, 98, 44, 6)
    paint(canvas, cover(display), '#123f78', '#0d2f5c', py, 16, 44)
    paint(canvas, cover(display + 2.5), '#55adf5', '#1f6fc9', py, 16, 44)
    paint(canvas, cover(rrect(px, py, 60, 26, 90, 35, 2.5)), '#ffffff', '#d8ecff', py, 26, 35)
    gloss(canvas, cover(display + 2.5) * np.clip((31 - py) / 12, 0, 1), .32)
    # The keys: three columns of graphite, the fourth a blue + and a tall blue =.
    xs, ys, w, h = (30, 48, 66, 84), (52, 66, 80, 94), 14, 11
    for col, x in enumerate(xs):
        for row, y in enumerate(ys):
            if col == 3 and row == 3: continue
            bottom = y + h + (14 if col == 3 and row == 2 else 0)
            key = rrect(px, py, x, y, x + w, bottom, 3.5)
            if col == 3:
                paint(canvas, cover(key), '#123f78', '#0d2f5c', py, y, bottom)
                paint(canvas, cover(key + 1.6), '#55adf5', '#1f6fc9', py, y, bottom)
            else:
                paint(canvas, cover(key), '#26303a', '#1b232b', py, y, bottom)
                paint(canvas, cover(key + 1.6), '#5d6874', '#3a4652', py, y, bottom)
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
