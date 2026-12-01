#!/usr/bin/env python3
"""Draw apps/puzzles/icon.png (256 x 256, alpha): a playing card with a red heart, leaning in front of a
silver puzzle board whose grid has a few cells filled in blue: the cards and the grid games of the pack.

The store apps' icons are one family with Home's own drawn icons (tools/build_app_icons.py, whose primitives they
use, on the same 128-unit grid): one object, front-facing and centred inside the 116-unit optical bound, lit from
above (top-to-bottom gradients, a restrained gloss on the upper part, the drop shadow below), silver or white bodies
with a 3-unit graphite edge, medium-blue glass for the accent, no text and no enclosing tile. A second colour only
where the meaning needs it.

    python3 apps/puzzles/make_icon.py [OUTPUT]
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
from build_app_icons import finish, gloss, turned  # noqa: E402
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


def heart(px, py, cx, cy, size):
    """Signed distance to a heart `size` wide centred on (cx, cy): the classic parametric heart as a polygon."""
    t = np.linspace(0, 2 * np.pi, 160, endpoint=False)
    hx, hy = 16 * np.sin(t)**3, -(13 * np.cos(t) - 5 * np.cos(2 * t) - 2 * np.cos(3 * t) - np.cos(4 * t))
    k = size / 34
    points = list(zip(cx + hx * k, cy + (hy + 2.5) * k))
    edges = list(zip(points, points[1:] + points[:1]))
    inside = np.zeros(px.shape, bool)
    for (ax, ay), (bx, by) in edges:
        crosses = (ay > py) != (by > py)
        inside ^= crosses & (px < ax + (py - ay) * (bx - ax) / np.where(by == ay, 1, by - ay))
    return stroke(px, py, points + points[:1], 0) * np.where(inside, -1, 1)


def render():
    px, py = grid()
    canvas = np.zeros(px.shape + (4,))
    # The board: a silver tile, a 4 x 4 grid of white cells, some filled in blue.
    bx, by = turned(px, py, 84, 46, -.13)
    board = rrect(bx, by, 48, 10, 119, 81, 10)
    shade(canvas, board, 1, 4, .22)
    paint(canvas, cover(board), '#55616d', '#2f3a45', py, 8, 90)
    paint(canvas, cover(board + 3), '#eef2f6', '#b3bec9', py, 8, 90)
    filled = {(0, 0), (0, 2), (1, 1), (1, 2), (2, 1)}
    for row in range(3):
        for col in range(3):
            x, y = 55 + col * 20, 17 + row * 20
            cell = rrect(bx, by, x, y, x + 17, y + 17, 3)
            if (row, col) in filled:
                paint(canvas, cover(cell), '#123f78', '#0d2f5c', by, y, y + 17)
                paint(canvas, cover(cell + 1.6), '#55adf5', '#1f6fc9', by, y, y + 17)
            else:
                paint(canvas, cover(cell), '#8c97a3', '#8c97a3', by, y, y + 17)
                paint(canvas, cover(cell + 1.3), '#ffffff', '#e4ebf2', by, y, y + 17)
    gloss(canvas, cover(board + 3) * np.clip((40 - by) / 30, 0, 1), .2)
    # The card in front, leaning the other way: white, a graphite edge, a big heart and two corner pips.
    cx, cy = turned(px, py, 42, 75, .1)
    card = rrect(cx, cy, 11, 35, 73, 115, 8)
    shade(canvas, card)
    paint(canvas, cover(card), '#2f3a45', '#1f2831', py, 35, 115)
    paint(canvas, cover(card + 3), '#ffffff', '#e4ebf2', py, 35, 115)
    for shape, y0, y1, rim in (
        (heart(cx, cy, 42, 76, 46), 53, 99, 2.6), (heart(cx, cy, 23, 49,
                                                         12), 43, 56, 1.2), (heart(cx, cy, 61, 102, 12), 95, 108, 1.2)
    ):
        paint(canvas, cover(shape), '#9e1f26', '#7c161c', cy, y0, y1)
        paint(canvas, cover(shape + rim), '#f0646a', '#c8283a', cy, y0, y1)
    gloss(canvas, cover(card + 3) * np.clip((72 - cy) / 34, 0, 1), .22)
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
