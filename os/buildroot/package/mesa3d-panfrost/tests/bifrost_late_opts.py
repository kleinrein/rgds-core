#!/usr/bin/env python3
"""Shaders with loops, early exits, per-pixel branching and inexact arithmetic must compute the same
values with and without the compiler's late optimisations (BIFROST_MESA_DEBUG=nolateopt).

Trip counts and operands are uniforms or depend on the pixel, so nothing is folded when compiling.

usage: python3 bifrost_late_opts.py"""
import ctypes as C
import struct

import gles
from gles import gl

# Counted loops: plain, with a break, with a continue, and nested
FS_LOOPS = """#version 300 es
precision highp float;
uniform int count, stop, skip;
out vec4 o;
void main() {
    float plain = 0.0;
    for (int i = 0; i < count; i++)
        plain += 1.0;
    float broke = 0.0;
    for (int i = 0; i < count; i++) {
        if (i == stop)
            break;
        broke += 1.0;
    }
    float skipped = 0.0;
    for (int i = 0; i < count; i++) {
        if (i == skip)
            continue;
        skipped += 1.0;
    }
    float nested = 0.0;
    for (int i = 0; i < count; i++)
        for (int j = 0; j <= i; j++)
            nested += 1.0;
    o = vec4(plain, broke, skipped, nested) / 32.0;
}"""
# A loop whose exit test is not at the top, and one that exits from two places
FS_EXITS = """#version 300 es
precision highp float;
uniform int count, limit;
out vec4 o;
void main() {
    float once = 0.0;
    int i = 0;
    do {
        once += 1.0;
        i++;
    } while (i < count);
    float capped = 0.0;
    for (int j = 0; j < count; j++) {
        capped += 2.0;
        if (capped >= float(limit))
            break;
    }
    o = vec4(once / 32.0, capped / 32.0, 0.0, 1.0);
}"""
# Neighbouring pixels take different trip counts and branches, then all sample a texture: the
# derivatives for the lookup need every pixel of a 2x2 block running again after the loop
FS_PIXELS = """#version 300 es
precision highp float;
uniform sampler2D tex;
uniform int base;
out vec4 o;
void main() {
    int n = base + (int(gl_FragCoord.x) & 3);
    float s = 0.0;
    for (int i = 0; i < n; i++)
        s += 1.0;
    float e = 0.0;
    if ((int(gl_FragCoord.y) & 1) == 0)
        e = 1.0;
    if (n != base)
        e += 2.0;
    vec4 t = texture(tex, gl_FragCoord.xy / 16.0);
    o = vec4(s / 8.0, e / 4.0, t.r, t.g);
}"""
# Integer comparisons against zero that only feed a branch
FS_EQUAL = """#version 300 es
precision highp float;
uniform int a, b;
out vec4 o;
void main() {
    float r = 0.25, g = 0.25, bl = 0.25;
    if (a == 0)
        r = 1.0;
    if (b != 0)
        g = 1.0;
    if (a - b == 0)
        bl = 1.0;
    else if (a + b != 0)
        bl = 0.5;
    o = vec4(r, g, bl, 1.0);
}"""
# a * (b * s) + c * s has a multiplier shared by both products. A precise result must be the one
# obtained by evaluating the expression as written, with or without a fused multiply-add.
FS_PRECISE = """#version 310 es
#extension GL_EXT_gpu_shader5 : require
precision highp float;
uniform float a, b, c, s, want, fused;
out vec4 o;
void main() {
    precise float exact = a * (b * s) + c * s;
    o = vec4(exact == want || exact == fused ? 1.0 : 0.0, 0.0, 0.0, 1.0);
}"""
FS_LOOSE = FS_PRECISE.replace('precise float', 'float')


def f32(value):
    return struct.unpack('f', struct.pack('f', value))[0]


def set_ints(prog, **values):
    gl.glUseProgram(prog)
    for name, value in values.items():
        gl.glUniform1i(gl.glGetUniformLocation(prog, name.encode()), value)


def scaled(*values):
    return tuple(min(255, round(v * 255)) for v in values)


dpy, cfg = gles.open_display()
gles.make_current(dpy, gles.create_context(dpy, cfg))
gles.report_renderer()
gles.bind_target(gles.new_texture())
report = gles.Report()
check = report.check

loops = gles.link_program(gles.VS_FULL, FS_LOOPS)
for count, stop, skip in ((0, 0, 0), (1, 5, 5), (5, 2, 3), (7, 0, 6), (6, 9, 0), (3, 2, 2)):
    set_ints(loops, count=count, stop=stop, skip=skip)
    gles.draw(loops)
    broke = stop if 0 <= stop < count else count
    skipped = count - (1 if 0 <= skip < count else 0)
    nested = count * (count + 1) // 2
    check(
        'loops count %d stop %d skip %d' % (count, stop, skip), gles.pixel(),
        scaled(count / 32, broke / 32, skipped / 32, nested / 32)
    )

exits = gles.link_program(gles.VS_FULL, FS_EXITS)
for count, limit in ((0, 4), (1, 4), (6, 4), (6, 100), (3, 6)):
    set_ints(exits, count=count, limit=limit)
    gles.draw(exits)
    capped = 0
    for _ in range(count):
        capped += 2
        if capped >= limit:
            break
    check('exits count %d limit %d' % (count, limit), gles.pixel(), scaled(max(count, 1) / 32, capped / 32, 0, 1))

# Each mip level has its own colour; the lookup below is one texel per pixel, so level 0 (red)
mips = C.c_uint()
gl.glGenTextures(1, C.byref(mips))
gl.glBindTexture(0x0DE1, mips)
gl.glTexStorage2D(0x0DE1, 5, 0x8058, 16, 16)
for level, colour in enumerate(((255, 0), (0, 255), (0, 255), (0, 255), (0, 255))):
    size = 16 >> level
    gl.glTexSubImage2D(0x0DE1, level, 0, 0, size, size, 0x1908, 0x1401, bytes(colour + (0, 255)) * (size * size))
gl.glTexParameteri(0x0DE1, 0x2801, 0x2700)  # MIN_FILTER NEAREST_MIPMAP_NEAREST
gl.glTexParameteri(0x0DE1, 0x2800, 0x2600)  # MAG_FILTER NEAREST
pixels = gles.link_program(gles.VS_FULL, FS_PIXELS)
for base in (0, 1, 4):
    set_ints(pixels, base=base, tex=0)
    gles.draw(pixels)
    for y in (0, 1, 6, 7):
        for x in (0, 1, 2, 3, 8, 9, 10, 11):
            trips = base + (x & 3)
            branch = (1 if y % 2 == 0 else 0) + (2 if x & 3 else 0)
            check('pixels base %d at %d,%d' % (base, x, y), gles.pixel(x, y), scaled(trips / 8, branch / 4, 1, 0))

equal = gles.link_program(gles.VS_FULL, FS_EQUAL)
for a, b in ((0, 0), (0, 3), (3, 0), (3, 3), (3, -3), (-1, 2)):
    set_ints(equal, a=a, b=b)
    gles.draw(equal)
    blue = 1 if a == b else 0.5 if a + b else 0.25
    check('equality a %d b %d' % (a, b), gles.pixel(), scaled(1 if a == 0 else 0.25, 1 if b else 0.25, blue, 1))
report.gl_error('integer steps')

if gles.has_extension('GL_EXT_gpu_shader5'):
    precise = gles.link_program(gles.VS_FULL.replace('300 es', '310 es'), FS_PRECISE)
    loose = gles.link_program(gles.VS_FULL.replace('300 es', '310 es'), FS_LOOSE)
    # 3 * (1/3 * s) - s: the exact terms cancel, the factored form 3 * 1/3 - 1 does not
    for a, b, c, s in ((3.0, 1.0 / 3.0, -1.0, 50331648.0), (7.0, 1.0 / 7.0, -1.0, 12345678.0), (1.5, 2.25, 0.125, 3.0)):
        product = f32(f32(b) * s)
        want = f32(f32(a * product) + f32(c * s))
        fused = f32(a * product + f32(c * s))
        for prog in (precise, loose):
            gl.glUseProgram(prog)
            for name, value in (('a', a), ('b', f32(b)), ('c', c), ('s', s), ('want', want), ('fused', fused)):
                gl.glUniform1f(gl.glGetUniformLocation(prog, name.encode()), value)
        gles.draw(precise)
        report.record('precise a %g b %g c %g s %g' % (a, b, c, s), gles.pixel()[0] == 255, 'want %g' % want)
        gles.draw(loose)
        print(
            'NOTE the same expression without precise', 'matches' if gles.pixel()[0] == 255 else 'differs', flush=True
        )
    report.gl_error('precise steps')
else:
    print('SKIP precise arithmetic: no GL_EXT_gpu_shader5', flush=True)

report.finish()
