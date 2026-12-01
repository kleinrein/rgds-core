#!/usr/bin/env python3
"""Draw apps/snake/icon.png (256 x 256, alpha): the old phone game's screen, a silver bezel round a green
monochrome LCD, the snake and its apple drawn in the LCD's own dark pixels.

The store apps' icons are one family with Home's own drawn icons (tools/build_app_icons.py, whose primitives they
use, on the same 128-unit grid): one object, front-facing and centred inside the 116-unit optical bound, lit from
above (top-to-bottom gradients, a restrained gloss on the upper part, the drop shadow below), silver or white bodies
with a 3-unit graphite edge, medium-blue glass for the accent, no text and no enclosing tile. A second colour only
where the meaning needs it.

    python3 apps/snake/make_icon.py [OUTPUT]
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


# The game on the LCD, one character per pixel: 's' the snake, 'h' its head, 'a' the apple.
LCD = (
    '...........',
    '.sssssss...',
    '.......s...',
    '.sssssss...',
    '.s.........',
    '.sssshh..a.',
    '...........',
)


def render():
    px, py = grid()
    canvas = np.zeros(px.shape + (4,))
    bezel = rrect(px, py, 8, 19, 120, 109, 16)
    shade(canvas, bezel)
    paint(canvas, cover(bezel), '#55616d', '#2f3a45', py, 20, 108)
    paint(canvas, cover(bezel + 3), '#eef2f6', '#b3bec9', py, 20, 108)
    # The LCD: green glass sunk in a graphite frame.
    glass = rrect(px, py, 18, 30, 110, 98, 6)
    paint(canvas, cover(glass + 2.5), '#2f3a45', '#1f2831', py, 27, 101)
    paint(canvas, cover(glass), '#c4dc96', '#9dbd6c', py, 30, 98)
    # Its pixels: square, with the LCD's hairline gaps, and a faint shadow each, as the real panel casts.
    size = 8.2
    x0, y0 = 64 - len(LCD[0]) * size / 2, 64 - len(LCD) * size / 2
    for dx, dy, colour in ((1.2, 1.2, '#8faf62'), (0, 0, '#2c3a22')):
        dots = np.full(px.shape, np.inf)
        for row, line in enumerate(LCD):
            for col, c in enumerate(line):
                if c == '.': continue
                x, y = x0 + col * size + dx, y0 + row * size + dy
                if c == 'a':
                    dot = np.hypot(px - x - size / 2, py - y - size / 2) - size * .55
                else:
                    dot = rrect(px, py, x + .5, y + .5, x + size - .5, y + size - .5, 1)
                dots = np.minimum(dots, dot)
        paint(canvas, cover(dots), colour, colour, py, 0, 1)
    eye = rrect(px, py, x0 + 6 * size + 3.5, y0 + 5 * size + 1.8, x0 + 6 * size + 6.3, y0 + 5 * size + 4.6, .4)
    paint(canvas, cover(eye), '#c4dc96', '#c4dc96', py, 0, 1)
    gloss(canvas, cover(glass) * np.clip((58 - py) / 26, 0, 1), .2)
    gloss(canvas, cover(rrect(px, py, 11, 23, 117, 40, 13)) * np.clip((40 - py) / 16, 0, 1), .3)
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
