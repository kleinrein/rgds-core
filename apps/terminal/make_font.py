#!/usr/bin/env python3
"""Bake apps/terminal/assets/mono-<px>.rgmf: JetBrains Mono (fonts/, SIL OFL 1.1) as fixed cells, one atlas per pixel
size the terminal draws at. The terminal lays its grid out in the panel's own pixels, so the RG DS (640x480) uses
13/16/20 and the RG DS Plus (1024x768, 1.6x) 21/26/32 for the same three text sizes.

Box drawing, block elements and braille are not baked: src/glyphs.hpp draws them so lines meet across cells.

Format (little endian): "RGMF", u16 version 1, u16 pixel size, u16 cell width, u16 cell height, u16 baseline,
u32 count, count x u32 code point (ascending), then count x (cell width x cell height) alpha bytes.

Needs Pillow with FreeType (Xcode's python3 has it). The baked files are committed; run this only to change them:

    python3 apps/terminal/make_font.py
"""
from pathlib import Path
import struct
import sys

from PIL import Image, ImageDraw, ImageFont

HERE = Path(__file__).resolve().parent
SOURCE = HERE / 'fonts' / 'JetBrainsMono-Regular.ttf'
DEST = HERE / 'assets'
# pixel size: cell height (line pitch). The width is the font's own advance, rounded.
SIZES = {13: 16, 16: 20, 20: 24, 21: 26, 26: 32, 32: 39}
WANTED = (
    list(range(0x20, 0x7F)) + list(range(0xA0, 0x180)) + list(range(0x370, 0x400)) + list(range(0x400, 0x530)) +
    list(range(0x2010, 0x2070)) + list(range(0x20A0, 0x20C0)) + list(range(0x2100, 0x2200)) +
    list(range(0x2190, 0x2400)) + list(range(0x25A0, 0x2800)) + list(range(0xE0A0, 0xE0D8)) + [0xFFFD]
)
# Drawn by the terminal itself (src/glyphs.hpp): box drawing, block elements, braille.
DRAWN = set(range(0x2500, 0x25A0)) | set(range(0x2800, 0x2900))


def cmap(path):
    """The font's mapped code points (cmap formats 4 and 12), without fontTools."""
    data = path.read_bytes()
    tables = struct.unpack_from('>H', data, 4)[0]
    offset = None
    for i in range(tables):
        tag, _, start, _ = struct.unpack_from('>4sIII', data, 12 + 16 * i)
        if tag == b'cmap': offset = start
    found = set()
    count = struct.unpack_from('>H', data, offset + 2)[0]
    for i in range(count):
        platform, encoding, sub = struct.unpack_from('>HHI', data, offset + 4 + 8 * i)
        at = offset + sub
        kind = struct.unpack_from('>H', data, at)[0]
        if kind == 4:
            segments = struct.unpack_from('>H', data, at + 6)[0] // 2
            ends = struct.unpack_from('>%dH' % segments, data, at + 14)
            starts = struct.unpack_from('>%dH' % segments, data, at + 16 + 2 * segments)
            deltas = struct.unpack_from('>%dh' % segments, data, at + 16 + 4 * segments)
            ranges_at = at + 16 + 6 * segments
            ranges = struct.unpack_from('>%dH' % segments, data, ranges_at)
            for s in range(segments):
                for cp in range(starts[s], ends[s] + 1):
                    if cp == 0xFFFF: continue
                    if ranges[s] == 0:
                        glyph = (cp + deltas[s]) & 0xFFFF
                    else:
                        where = ranges_at + 2 * s + ranges[s] + 2 * (cp - starts[s])
                        glyph = struct.unpack_from('>H', data, where)[0]
                        if glyph: glyph = (glyph + deltas[s]) & 0xFFFF
                    if glyph: found.add(cp)
        elif kind == 12:
            groups = struct.unpack_from('>I', data, at + 12)[0]
            for g in range(groups):
                first, last, _ = struct.unpack_from('>III', data, at + 16 + 12 * g)
                found.update(range(first, last + 1))
    return found


def bake(size, cell_h, points):
    font = ImageFont.truetype(str(SOURCE), size)
    cell_w = int(round(font.getlength('M')))
    # Centre capitals-with-descenders in the cell: the baseline sits where "Hg" is balanced.
    _, top, _, bottom = font.getbbox('Hg', anchor='ls')
    baseline = int(round((cell_h - (bottom - top)) / 2 - top))
    blob = bytearray()
    for cp in points:
        image = Image.new('L', (cell_w, cell_h), 0)
        draw = ImageDraw.Draw(image)
        ch = chr(cp)
        x = (cell_w - font.getlength(ch)) / 2
        draw.text((x, baseline), ch, font=font, fill=255, anchor='ls')
        blob += image.tobytes()
    header = b'RGMF' + struct.pack('<HHHHHI', 1, size, cell_w, cell_h, baseline, len(points))
    out = DEST / ('mono-%d.rgmf' % size)
    out.write_bytes(header + struct.pack('<%dI' % len(points), *points) + bytes(blob))
    print(
        '%s: %d glyphs, cell %dx%d, baseline %d, %d KB' %
        (out.name, len(points), cell_w, cell_h, baseline, out.stat().st_size // 1024)
    )


def main():
    DEST.mkdir(exist_ok=True)
    have = cmap(SOURCE)
    points = sorted(cp for cp in set(WANTED) if cp in have and cp not in DRAWN)
    for size, cell_h in SIZES.items():
        bake(size, cell_h, points)
    return 0


if __name__ == '__main__':
    sys.exit(main())
