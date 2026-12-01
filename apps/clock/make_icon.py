#!/usr/bin/env python3
"""Draw apps/clock/icon.png (256 x 256, alpha): an alarm clock, silver bells over a silver case, a
white face with graphite ticks and blue hands at ten past ten, on two short feet.

The store apps' icons are one family with Home's own drawn icons (tools/build_app_icons.py, whose primitives they
use, on the same 128-unit grid): one object, front-facing and centred inside the 116-unit optical bound, lit from
above (top-to-bottom gradients, a restrained gloss on the upper part, the drop shadow below), silver or white bodies
with a 3-unit graphite edge, medium-blue glass for the accent, no text and no enclosing tile. A second colour only
where the meaning needs it.

    python3 apps/clock/make_icon.py [OUTPUT]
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


def bell(px, py, cx, cy, nx, ny):
    """A dome facing outward along (nx, ny): a disc with its inner part cut off."""
    return np.maximum(np.hypot(px - cx, py - cy) - 16, -((px - cx) * nx + (py - cy) * ny) - 5)


def render():
    px, py = grid()
    canvas = np.zeros(px.shape + (4,))
    cx, cy = 64, 67
    ring = np.hypot(px - cx, py - cy)
    case = ring - 45
    feet = np.minimum(
        stroke(px, py, [(cx - 27, 101), (cx - 34, 113)], 9), stroke(px, py, [(cx + 27, 101), (cx + 34, 113)], 9)
    )
    bells = np.minimum(bell(px, py, 32, 30, -.7, -.7), bell(px, py, 96, 30, .7, -.7))
    knob = np.minimum(stroke(px, py, [(cx, 13), (cx, 24)], 7), rrect(px, py, cx - 13, 7, cx + 13, 16, 4.5))
    shade(canvas, np.minimum(np.minimum(case, feet), np.minimum(bells, knob)))
    paint(canvas, cover(feet), '#2f3a45', '#1f2831', py, 97, 117)
    paint(canvas, cover(feet + 2.5), '#6d7885', '#3d4853', py, 97, 117)
    for part, y0, y1 in ((knob, 8, 26), (bells, 14, 50)):
        paint(canvas, cover(part), '#55616d', '#2f3a45', py, y0, y1)
        paint(canvas, cover(part + 3), '#eef2f6', '#a9b5c1', py, y0, y1)
    gloss(canvas, cover(bells + 3) * np.clip((34 - py) / 18, 0, 1), .34)
    # The case: a graphite edge, a silver ring, a thin graphite line, then the face.
    paint(canvas, cover(case), '#55616d', '#2f3a45', py, 22, 112)
    paint(canvas, cover(case + 3), '#eef2f6', '#a9b5c1', py, 22, 112)
    paint(canvas, cover(ring - 37), '#6d7885', '#55616d', py, 30, 104)
    paint(canvas, cover(ring - 35), '#ffffff', '#e4ebf2', py, 32, 102)
    ticks = np.full(px.shape, np.inf)
    for hour in range(12):
        a = hour * np.pi / 6
        inner = 25 if hour % 3 == 0 else 28
        ticks = np.minimum(
            ticks,
            stroke(
                px, py, [(cx + inner * np.sin(a), cy - inner * np.cos(a)), (cx + 31 * np.sin(a), cy - 31 * np.cos(a))],
                4 if hour % 3 == 0 else 2.6
            )
        )
    paint(canvas, cover(ticks), '#55616d', '#3d4853', py, 32, 102)
    hands = np.minimum(
        stroke(px, py, [(cx, cy), (cx - 15, cy - 9)], 7), stroke(px, py, [(cx, cy), (cx + 19, cy - 16)], 5.5)
    )
    paint(canvas, cover(hands + 1.2), '#123f78', '#0d2f5c', py, 40, 80)
    paint(canvas, cover(hands), '#55adf5', '#1f6fc9', py, 45, 75)
    paint(canvas, cover(np.hypot(px - cx, py - cy) - 5), '#2f3a45', '#1f2831', py, cy - 5, cy + 5)
    gloss(canvas, cover(ring - 34) * np.clip((cy - 6 - py) / 30, 0, 1), .22)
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
