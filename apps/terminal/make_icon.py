#!/usr/bin/env python3
"""Draw apps/terminal/icon.png (256 x 256, alpha): a small silver monitor on a stand, its dark glass showing a
green prompt chevron and a blue cursor block.

The store apps' icons are one family with Home's own drawn icons (tools/build_app_icons.py, whose primitives they
use, on the same 128-unit grid): one object, front-facing and centred inside the 116-unit optical bound, lit from
above (top-to-bottom gradients, a restrained gloss on the upper part, the drop shadow below), silver or white bodies
with a 3-unit graphite edge, medium-blue glass for the accent, no text and no enclosing tile. A second colour only
where the meaning needs it.

    python3 apps/terminal/make_icon.py [OUTPUT]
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


def render():
    px, py = grid()
    canvas = np.zeros(px.shape + (4,))
    # The stand: a neck and a foot under the case.
    stand = np.minimum(rrect(px, py, 56, 96, 72, 112, 2), rrect(px, py, 38, 108, 90, 117, 4))
    case = rrect(px, py, 10, 14, 118, 100, 12)
    shade(canvas, np.minimum(case, stand))
    paint(canvas, cover(stand), '#55616d', '#2f3a45', py, 96, 117)
    paint(canvas, cover(stand + 2.5), '#e6ebf0', '#a9b5c1', py, 96, 117)
    paint(canvas, cover(case), '#55616d', '#2f3a45', py, 14, 100)
    paint(canvas, cover(case + 3), '#eef2f6', '#b3bec9', py, 14, 100)
    gloss(canvas, cover(rrect(px, py, 14, 17, 114, 52, 10)) * np.clip((52 - py) / 34, 0, 1), .3)
    # The glass: deep graphite with a faint blue, the prompt on it.
    glass = rrect(px, py, 20, 23, 108, 90, 6)
    paint(canvas, cover(glass), '#10161d', '#0b1016', py, 23, 90)
    paint(canvas, cover(glass + 2.5), '#1d2a38', '#121a23', py, 23, 90)
    chevron = stroke(px, py, [(33, 41), (47, 53), (33, 65)], 7)
    paint(canvas, cover(chevron), '#5fd08a', '#2f9f5e', py, 38, 68)
    cursor = rrect(px, py, 55, 59, 79, 67, 2)
    paint(canvas, cover(cursor), '#7cc4ff', '#3a8ee8', py, 59, 67)
    gloss(canvas, cover(glass + 2.5) * np.clip((44 - py) / 20, 0, 1), .18)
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
