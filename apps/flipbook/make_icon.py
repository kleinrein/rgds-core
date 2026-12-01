#!/usr/bin/env python3
"""Draw apps/flipbook/icon.png (256 x 256, alpha): a flip book, a stack of white pages with the top page's
corner turning, and on it a ball bouncing across the frames: pale onion-skin ghosts, then the blue ball itself.

The store apps' icons are one family with Home's own drawn icons (tools/build_app_icons.py, whose primitives they
use, on the same 128-unit grid): one object, front-facing and centred inside the 116-unit optical bound, lit from
above (top-to-bottom gradients, a restrained gloss on the upper part, the drop shadow below), silver or white bodies
with a 3-unit graphite edge, medium-blue glass for the accent, no text and no enclosing tile. A second colour only
where the meaning needs it.

    python3 apps/flipbook/make_icon.py [OUTPUT]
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
from build_pictochat_icon import paint, rrect, stroke, triangle  # noqa: E402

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
    pages = [rrect(px, py, 10 + k, 10 + k, 104 + k, 104 + k, 7) for k in (14, 7, 0)]
    shade(canvas, np.minimum(pages[0], pages[2]))
    for page, top in zip(pages[:2], ('#dfe6ed', '#eef2f6')):
        paint(canvas, cover(page), '#2f3a45', '#1f2831', py, 10, 118)
        paint(canvas, cover(page + 2.5), top, '#b3bec9', py, 10, 118)
    # The top page, its lower right corner lifting as it turns.
    fold = 182  # the fold line: px + py = fold
    front = np.maximum(pages[2], (px + py - fold) / np.sqrt(2))
    paint(canvas, cover(front), '#2f3a45', '#1f2831', py, 10, 104)
    paint(canvas, cover(front + 3), '#ffffff', '#e4ebf2', py, 10, 104)
    # The ball's path: it comes down on the left, squashes on the ground and leaps; ghosts, then the ball.
    paint(canvas, cover(stroke(px, py, [(20, 89), (76, 89)], 2.4)), '#b8c6d4', '#b8c6d4', py, 0, 1)

    # Where the ball was in the frames before: evenly spaced in time along the bounce, fainter the older.
    xs = np.linspace(16, 70, 400)
    ys = 80 - (xs - 38)**2 * np.where(xs < 38, .13, .045)
    run = np.concatenate([[0], np.cumsum(np.hypot(np.diff(xs), np.diff(ys)))])
    for k, strength in enumerate((.2, .32, .46, .6)):
        i = np.searchsorted(run, run[-1] - 21 * (4 - k))
        squash = 1.25 if abs(xs[i] - 38) < 4 else 1
        gx, gy = xs[i], min(ys[i], 81.5) if squash > 1 else ys[i]
        ghost = (np.hypot((px - gx) / (8 * squash), (py - gy) * squash / 8) - 1) * 8 / squash
        paint(canvas, cover(ghost) * strength, '#2f8ae6', '#2f8ae6', py, 0, 1)
    ball = np.hypot(px - 70, py - 34) - 11
    paint(canvas, cover(ball), '#123f78', '#0d2f5c', py, 22, 44)
    paint(canvas, cover(ball + 2.5), '#6bb8f7', '#1f6fc9', py, 22, 44)
    paint(canvas, cover(np.hypot(px - 66.5, py - 30) - 3.5), '#ffffff', '#ffffff', py, 0, 1)
    # The turning corner: the back of the page, lit on its upper edge, over a soft shadow.
    flap = triangle(px, py, (fold - 104, 104), (104, fold - 104), (fold - 104 + 2, fold - 104 + 2))
    shade(canvas, flap, -2, -2, .3)
    paint(canvas, cover(flap), '#2f3a45', '#1f2831', py, 76, 104)
    paint(canvas, cover(flap + 2.5), '#f4f7fa', '#b3bec9', py, 72, 104)
    gloss(canvas, cover(front + 3) * np.clip((56 - py) / 44, 0, 1), .16)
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
