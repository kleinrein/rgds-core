"""Audit independently illustrated World icons against the launcher's asset list."""
import hashlib
from pathlib import Path
import re
import struct

ROOT = Path(__file__).resolve().parents[1]


def required(pack):
    header = (ROOT / 'src/launcher/worlds.hpp').read_text()
    names = set(re.findall(r'"([a-z0-9_-]+)"', header.split('world_ui_icons[] = {')[1].split('};')[0]))
    screens = pack / 'screens.txt'
    if screens.exists():
        for line in screens.read_text().splitlines():
            fields = line.split('#')[0].split()
            if len(fields) >= 3 and re.fullmatch('[a-z0-9_-]{1,48}', fields[2]):
                names.add(fields[2])
    return names


def artwork_id(path):
    """Compare pixels, ignoring metadata and whether BMP rows are stored bottom-up."""
    if not path.is_file():
        raise ValueError('missing artwork')
    if path.stat().st_size > 256 * 1024:
        raise ValueError('exceeds 256 KiB')
    data = path.read_bytes()
    if len(data) < 54 or data[:2] != b'BM':
        raise ValueError('invalid BMP')
    offset = struct.unpack_from('<I', data, 10)[0]
    w, h, planes, bits, compression = struct.unpack_from('<iiHHI', data, 18)
    if w <= 0 or w != abs(h) or planes != 1 or bits != 32 or compression not in (0, 3):
        raise ValueError('expected a square 32-bit BMP')
    pixels = data[offset:offset + w * w * 4]
    if offset < 54 or len(pixels) != w * w * 4:
        raise ValueError('invalid BMP pixel data')
    alpha = pixels[3::4]
    if min(alpha) or max(alpha) < 128 or len(set(alpha)) < 16:
        raise ValueError('expected visible artwork with smooth transparent edges')
    if h > 0:
        stride = w * 4
        pixels = b''.join(pixels[i:i + stride] for i in range(len(pixels) - stride, -1, -stride))
    return hashlib.sha256(pixels).digest()


def audit(packs):
    """Return per-pack issues, including art left over from a different World."""
    issues = {pack: [] for pack in packs}
    owners = {}
    for pack in issues:
        for name in sorted(required(pack)):
            path = pack / 'icons' / (name + '.bmp')
            try:
                key = artwork_id(path)
            except ValueError as error:
                issues[pack].append(f'{name}: {error}')
                continue
            owners.setdefault(key, {}).setdefault(pack, []).append(name)
    for matches in owners.values():
        if len(matches) > 1:
            for pack, names in matches.items():
                others = ', '.join(p.name for p in matches if p != pack)
                issues[pack].append(f'{", ".join(names)}: same artwork as {others}')
    return issues


def proof(pack, target):
    """Show icons together on their actual panel colour for visual style review."""
    from PIL import Image, ImageDraw, ImageFont
    palette = pack / 'palette.ini'
    if not palette.exists():
        palette = pack / 'light.ini'
    colours = dict(line.split('=', 1) for line in palette.read_text().splitlines() if '=' in line)
    names = sorted(required(pack))
    columns = 7
    sheet = Image.new('RGB', (columns * 120, ((len(names) + columns - 1) // columns) * 116), '#' + colours['panel'])
    draw = ImageDraw.Draw(sheet)
    font = ImageFont.load_default()
    for i, name in enumerate(names):
        x, y = i % columns * 120, i // columns * 116
        path = pack / 'icons' / (name + '.bmp')
        try:
            artwork_id(path)
        except ValueError:
            draw.text((x + 60, y + 48), 'MISSING', fill='#' + colours['ink'], font=font, anchor='mm')
        else:
            with Image.open(path) as bmp:
                tile = bmp.convert('RGBA').resize((86, 86), Image.Resampling.LANCZOS)
                sheet.paste(tile, (x + 17, y + 6), tile)
        draw.text((x + 60, y + 101), name, fill='#' + colours['ink'], font=font, anchor='mm')
    target.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(target)
