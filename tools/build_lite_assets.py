"""Rebuild the NDS Lite graph paper, pixel pictograms and short UI transients."""
from math import exp, pi, sin
from pathlib import Path
import struct
import wave

from PIL import Image, ImageDraw
from world_icons import required

ROOT = Path(__file__).resolve().parents[1] / 'themes/worlds/nds-lite'
# Seven rows per glyph, high bit at the left.
GLYPHS = """
album 7f41495563417f
apps 77777700777777
battery 00007e53537e00
book 367f4949497f08
camera 1c7f416d6d417f
chat 7f4155417f1020
clock 1c2a494d41221c
compass 1c23474f71621c
contrast 1c3a7979793a1c
controls 003e496b415522
daylight 49221c3e1c2249
display 7f4141417f081c
fast 486c367f366c48
files 307f407f41417f
game 3c42425a5a7e3e
games 3e225f51517f70
globe 1c2a497f492a1c
grid 55550055550055
heart 36777f7f3e1c08
home 081c3e7f363636
info 0800180808081c
key 06090916387060
library 72757575757572
load 08082a1c08417f
logout 78140a7f0a1478
microphone 1c1c1c493e081c
motion 04227f22140800
music 0f090909397333
palette 1c22554943300c
play 2030383c383020
power 082a494941221c
profile 1c22221c22417f
restart 1d233f0141221c
save 7e52527e62627e
settings 493e6349633e49
shader 7f55415541557f
shutdown 0808082a1c0800
sleep 1e02041e204078
sliders 20447f04207f20
sound 040c3575750c04
sun 08142a552a1408
system 3e6b3e6b3e6b3e
touch 0814141715413e
trash 1c7f222a2a223e
type 7f49080808081c
update 081c2a0808417f
vibrate 1c5d5d5d5d5d1c
wallpaper 7f51434549517f
wifi 3e41001c220008
"""


def icons():
    patterns = dict(row.split() for row in GLYPHS.strip().splitlines())
    assert required(ROOT) == patterns.keys()
    (ROOT / 'icons').mkdir(exist_ok=True)
    for key, code in patterns.items():
        im = Image.new('RGBA', (384, 384))
        d = ImageDraw.Draw(im)
        d.rounded_rectangle((6, 6, 377, 377), 22, '#656778')
        d.rounded_rectangle((14, 14, 369, 369), 14, '#fafafa')
        color = ['#b72792', '#224eca', '#19974f', '#bd8510'][sum(bytes.fromhex(code)) % 4]
        d.rectangle((26, 26, 357, 357), color)
        for y, bits in enumerate(bytes.fromhex(code)):
            for x in range(7):
                if bits & (64 >> x):
                    a, b = 52 + 40 * x, 52 + 40 * y
                    d.rectangle((a, b, a + 39, b + 39), 'white')
        pixels = im.resize((96, 96), Image.Resampling.LANCZOS).tobytes('raw', 'BGRA')
        dib = struct.pack('<IiiHHIIiiII', 108, 96, -96, 1, 32, 3, len(pixels), 0, 0, 0, 0)
        dib += struct.pack('<5I', 0xff0000, 0xff00, 0xff, 0xff000000, 0x73524742) + bytes(48)
        header = struct.pack('<2sIHHI', b'BM', 122 + len(pixels), 0, 0, 122)
        (ROOT / 'icons' / (key + '.bmp')).write_bytes(header + dib + pixels)


def paper():
    for name, h, step in [('base', 480, 120), ('scene', 432, 40)]:
        im = Image.new('RGB', (640, h), '#f8f8fc')
        d = ImageDraw.Draw(im)
        for y in range(0, h, 5):
            d.line((0, y, 639, y), '#efeff4', 2)
        for x in range(320 % step, 640, step):
            d.line((x, 0, x, h), '#d8d9e1', 2)
        for y in range(h // 2 % step, h, step):
            d.line((0, y, 639, y), '#d8d9e1', 2)
        im.save(ROOT / (name + '.bmp'))


# Original short UI effects. A lightly detuned whistle with a soft key click.
# Centre Hz, initial pitch offset, pulse ms, distance between echoes in ms.
CUES = {
    'navigate': (1360, -72, 55, 65), 'confirm': (1324, -9, 178, 230),
    'open': (881, -6, 157, 232), 'back': (1318, 7, 173, 230),
    'enable': (1475, -130, 98, 87), 'disable': (1070, 81, 97, 82),
    'favourite': (1580, -75, 114, 104), 'unfavourite': (1090, 87, 89, 93),
    'launch': (1100, -146, 174, 146), 'resume': (1170, -124, 125, 113),
    'save': (1300, 36, 111, 95), 'load': (1130, -54, 120, 95),
    'error': (485, 110, 116, 95), 'type': (1780, 210, 32, 0),
    'adjust': (1030, 280, 42, 0), 'lid-close': (703, 131, 168, 103),
    'lid-open': (930, -110, 181, 108),
}


def sounds():
    (ROOT / 'sounds').mkdir(exist_ok=True)
    for name, (hz, offset, ms, delay) in CUES.items():
        taps = [1.0]
        if name in ('open', 'confirm', 'back'):
            taps += [0.16, 0.09, 0.045]
        elif delay:
            taps += [0.18] if name == 'navigate' else [0.41, 0.19, 0.075]
        pcm = [0] * (32 * (ms + delay * (len(taps) - 1)))
        for i in range(ms * 32):
            t = i / 32000
            u = i / (ms * 32)
            phase = 2 * pi * (t * hz + offset * 0.008 * (1 - exp(-t / 0.008)))
            voice = sin(phase) + 0.096 * sin(2 * phase) + 0.13 * sin(phase + 61 * t)
            click = 0.26 * sin(phase * 2.81) * exp(-t * 530)
            envelope = min(1, i / 64) * exp(-1.6 * u) * min(1, 4 * (1 - u))
            if name in ('open', 'confirm', 'back'):
                voice = sin(phase) + 0.045 * sin(2 * phase)
                click *= 0.12
                envelope = min(1, t / 0.023) * min(1, (1 - u) ** 2 * 2.6)
            elif name in ('type', 'adjust'):
                # A short, dry impact with an inharmonic body for the sliding panels.
                voice = sin(phase) + 0.64 * sin(1.53 * phase) + 0.33 * sin(2.12 * phase)
                # Keep the mechanical impacts well below the sustained selection tone.
                envelope = 0.075 * min(1, i / 9) * exp(-6 * u) * (1 - u)
            for j, level in enumerate(taps):
                pcm[i + j * delay * 32] += round(13700 * level * envelope * (voice + click))
        with wave.open(str(ROOT / 'sounds' / (name + '.wav')), 'wb') as f:
            f.setparams((1, 2, 32000, 0, 'NONE', ''))
            f.writeframes(struct.pack(f'<{len(pcm)}h', *pcm))


if __name__ == '__main__':
    icons()
    paper()
    sounds()
