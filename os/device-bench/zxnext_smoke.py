"""Generate a NEX input probe and play-shot --drive scripts, then check captured ULA pixels."""
from pathlib import Path
import sys

root = Path(sys.argv[1])
rows = ('^zxcv', 'asdfg', 'qwert', '12345', '09876', 'poiuy', '#lkjh', ' $mnb')
checks = {}


def probe():
    # A single 16K bank at C000. White ink on black. Write each active-low
    # keyboard half-row and the active-high Kempston port to the first scanline.
    image = bytearray(512 + 16384)
    image[:10] = b'NextV1.2\0\1'
    image[12:16] = bytes.fromhex('fe bf 00 c0')
    image[18] = 1
    code = bytearray.fromhex('f3 21 00 58 06 09 36 47 23 10 fb')
    loop = len(code)
    for row in range(8):
        code.extend([0x3e, 255 ^ (1 << row), 0xdb, 0xfe, 0x2f, 0xe6, 31, 0x32, row, 0x40])
    code.extend([0xdb, 0x1f, 0x32, 8, 0x40, 0xc3, loop, 0xc0])
    image[512:512 + len(code)] = code
    return image


def shot(name, keys='', joy=0, buttons='-', frames=3):
    checks[name] = [sum(1 << i for i, key in enumerate(row) if key in keys) for row in rows] + [joy]
    return f'run {frames} {buttons}\ngameshot {name}\n'


script = shot('idle') + 'shot keyboard\ntap 51 346\nrun 2 -\ntap 51 269\n' + shot('caps', '^a')
script += shot('release', frames=10) + 'tap 530 346\nrun 2 -\ntap 51 269\n' + shot('symbol', '$a')
script += shot('shortcuts', '# 1m', buttons='START+SELECT+X+Y', frames=10)
for name, keys, joy in [('kempston', '', 57), ('sinclair1', '790 ', 0), ('sinclair2', '245 ', 0),
                        ('cursor', '870 ', 0), ('qaop', 'pqm ', 0)]:
    if name != 'kempston':
        script += 'tap 460 40\n'
    script += shot(name, keys, joy, 'UP+RIGHT+A+B')
script += 'shot selected\nquit\n'
restart = shot('remembered', 'oam', buttons='DOWN+LEFT+A') + 'tap 460 40\n'
restart += shot('wrapped', joy=22, buttons='DOWN+LEFT+A') + 'quit\n'
if '--check' in sys.argv:
    from PIL import Image
    for name, expected in checks.items():
        im = Image.open(root / (name + '.bmp')).convert('RGB')
        got = [sum(128 >> bit for bit in range(8) if im.getpixel((32 + x * 8 + bit, 32))[0] > 128)
               for x in range(9)]
        assert got == expected, (name, got, expected)
        print(name, 'ok')
else:
    root.mkdir(exist_ok=True, parents=True)
    (root / 'probe.nex').write_bytes(probe())
    (root / 'first.input').write_text(script)
    (root / 'second.input').write_text(restart)
