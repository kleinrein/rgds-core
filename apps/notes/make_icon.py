#!/usr/bin/env python3
"""Draw apps/notes/icon.png (256 x 256, alpha): a spiral notepad, white ruled paper with a graphite edge and
binding rings, two lines of blue handwriting, and the blue pencil writing them.

The store apps' icons are one family with Home's own drawn icons (tools/build_app_icons.py, whose primitives they
use, on the same 128-unit grid): one object, front-facing and centred inside the 116-unit optical bound, lit from
above (top-to-bottom gradients, a restrained gloss on the upper part, the drop shadow below), silver or white bodies
with a 3-unit graphite edge, medium-blue glass for the accent, no text and no enclosing tile. A second colour only
where the meaning needs it.

    python3 apps/notes/make_icon.py [OUTPUT]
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


def handwriting(x0, x1, base):
    """Joined-up loops (a prolate cycloid), as a pen writes them."""
    t = np.linspace(0, (x1 - x0) / 2.3, int((x1 - x0) * 3))
    return list(zip(x0 + 2.3 * t + 4 * np.sin(t), base - 4.5 + 4.5 * np.cos(t)))


def render():
    px, py = grid()
    canvas = np.zeros(px.shape + (4,))
    page = rrect(px, py, 12, 15, 100, 116, 8)
    shade(canvas, page)
    paint(canvas, cover(page), '#2f3a45', '#1f2831', py, 15, 116)
    paint(canvas, cover(page + 3), '#ffffff', '#e4ebf2', py, 15, 116)
    for y in range(46, 112, 14):
        paint(canvas, cover(stroke(px, py, [(23, y), (89, y)], 2.4)), '#b8c6d4', '#b8c6d4', py, 0, 1)
    ink = np.minimum(stroke(px, py, handwriting(23, 84, 41), 3.2), stroke(px, py, handwriting(23, 53, 55), 3.2))
    paint(canvas, cover(ink), '#4aa3f0', '#1f6fc9', py, 30, 56)
    # The binding: graphite rings through punched holes along the top.
    for x in range(22, 92, 12):
        paint(canvas, cover(np.hypot(px - x, py - 22) - 3), '#55616d', '#3d4853', py, 19, 25)
        ring = stroke(px, py, [(x, 22), (x, 9)], 5.5)
        paint(canvas, cover(ring), '#2f3a45', '#1f2831', py, 6, 24)
        paint(canvas, cover(ring + 1.4), '#d4dbe3', '#8c97a3', py, 6, 24)
    gloss(canvas, cover(rrect(px, py, 15, 26, 97, 70, 6)) * np.clip((70 - py) / 40, 0, 1), .2)
    # The pencil, its point where the second line stops: sharpened wood, a blue barrel, a silver ferrule.
    tx, ty, ex, ey = 58, 55, 115, 113
    length = np.hypot(ex - tx, ey - ty)
    ux, uy = (ex - tx) / length, (ey - ty) / length
    along = (px - tx) * ux + (py - ty) * uy
    across = np.abs(-(px - tx) * uy + (py - ty) * ux)
    width = 8.5
    barrel = np.maximum(np.maximum(across - width, 20 - along), along - length)
    cone = np.maximum(across - along * width / 20, np.maximum(-along, along - 20.5))
    pencil = np.minimum(barrel, cone)
    shade(canvas, pencil, 1, 4, .3)
    paint(canvas, cover(pencil), '#123f78', '#0d2f5c', py, 50, 116)
    paint(canvas, cover(np.maximum(barrel + 2.5, along - length + 15)), '#55adf5', '#1f6fc9', py, 60, 116)
    paint(canvas, cover(np.maximum(barrel + 2.5, length - 13 - along)), '#eef2f6', '#a9b5c1', py, 96, 116)
    paint(canvas, cover(np.maximum(cone + 2, -along + 2)), '#f6e7cc', '#dcc39a', py, 50, 75)
    paint(canvas, cover(np.maximum(cone, along - 7)), '#2f3a45', '#1f2831', py, 50, 70)
    gloss(
        canvas,
        cover(
            np.maximum(np.abs(-(px - tx) * uy + (py - ty) * ux + 3) - 2, np.maximum(21 - along, along - length + 14))
        ), .35
    )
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
