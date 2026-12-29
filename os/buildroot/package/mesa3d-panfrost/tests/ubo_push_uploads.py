#!/usr/bin/env python3
"""Uniform-buffer values must reach the shader whichever way the buffer was filled, and whenever it is
filled relative to the draws that use it.

Each step draws a rectangle whose colour comes from uniform buffers and compares a pixel. Steps marked
"one batch" issue two draws with an update between them and read back only afterwards, so the second
draw must pick up the update without any other state change.

usage: python3 ubo_push_uploads.py"""
import ctypes as C

import gles
from gles import BLUE, GREEN, RED, UNIFORM_BUFFER, floats, gl, rgba

BLOCK = 80
HALF = gles.SIZE // 2
LEFT, RIGHT = 1, HALF + 4

# 80-byte block: colour at offset 0, second at offset 64
FS_BLOCK = """#version 300 es
precision highp float;
layout(std140) uniform Blk { vec4 color; vec4 pad[3]; vec4 second; };
out vec4 o;
void main() { o = color + second; }"""
FS_BLOCK_SWAPPED = """#version 300 es
precision highp float;
layout(std140) uniform Blk { vec4 color; vec4 pad[3]; vec4 second; };
out vec4 o;
void main() { o = color.bgra + second; }"""
CS_TAIL = """#version 310 es
layout(local_size_x = 1) in;
layout(std430, binding = 1) writeonly buffer Out { vec4 second; };
void main() { second = vec4(0.0, 0.0, 1.0, 0.0); }"""
FS_PLAIN = """#version 300 es
precision highp float;
uniform vec4 u;
out vec4 o;
void main() { o = u; }"""
FS_TWO_BLOCKS = """#version 300 es
precision highp float;
layout(std140) uniform First { vec4 a; };
layout(std140) uniform Second { vec4 b; };
out vec4 o;
void main() { o = a + b; }"""
# One block read at a constant offset and at an offset known only when drawing
FS_TABLE = """#version 300 es
precision highp float;
layout(std140) uniform Table { vec4 fixed_entry; vec4 entry[3]; };
uniform int which;
out vec4 o;
void main() { o = fixed_entry + entry[which]; }"""
VS_TINT = """#version 300 es
layout(std140) uniform Tint { vec4 tint; };
out vec4 v;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
    v = tint;
}"""
# Full-viewport triangle for vertices 0 to 2; vertex 3 is one large point at the centre
VS_BOTH = """#version 300 es
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = gl_VertexID < 3 ? vec4(p * 2.0 - 1.0, 0.0, 1.0) : vec4(0.0, 0.0, 0.0, 1.0);
    gl_PointSize = 64.0;
}"""
FS_VARYING = """#version 300 es
precision highp float;
in vec4 v;
out vec4 o;
void main() { o = v; }"""


def block(colour, second=(0, 0, 0, 0)):
    return floats(*colour) + bytes(48) + floats(*second)


def bind(buf, point=0):
    gl.glBindBuffer(UNIFORM_BUFFER, buf)
    gl.glBindBufferBase(UNIFORM_BUFFER, point, buf)


dpy, cfg = gles.open_display()
gles.make_current(dpy, gles.create_context(dpy, cfg))
gles.report_renderer()
gles.bind_target(gles.new_texture())
report = gles.Report()
check = report.check

quad = gles.link_program(gles.VS_FULL, FS_BLOCK, bindings=[('Blk', 0)])
swapped = gles.link_program(gles.VS_FULL, FS_BLOCK_SWAPPED, bindings=[('Blk', 0)])
plain = gles.link_program(gles.VS_FULL, FS_PLAIN)
two = gles.link_program(gles.VS_FULL, FS_TWO_BLOCKS, bindings=[('First', 1), ('Second', 2)])
table = gles.link_program(gles.VS_FULL, FS_TABLE, bindings=[('Table', 3)])
tint = gles.link_program(VS_TINT, FS_VARYING, bindings=[('Tint', 4)])
capture = gles.link_program(gles.VS_CAPTURE, gles.FS_BLACK, feedback='cap')


def draw(prog=quad, x=0, width=gles.SIZE):
    gles.draw(prog, x, width)


def culled(prog=quad):
    """A draw whose triangles are all culled. The driver chooses its shader variants as for any draw, and no
    fragment is shaded: a block with no buffer behind it is never read by the GPU, which faults on that read."""
    gl.glEnable(0x0B44)
    gl.glCullFace(0x0408)
    draw(prog)
    gl.glDisable(0x0B44)


def one_batch(name, update, before, after, prog=quad):
    """Draw left, update, draw right; read back only at the end. before is None if the first draw may see the update."""
    draw(prog, 0, HALF)
    update()
    draw(prog, HALF, HALF)
    if before:
        check(name + ' (left, before)', gles.pixel(LEFT), before)
    check(name + ' (right, after)', gles.pixel(RIGHT), after)


# Whole and partial uploads, one draw each
buf = gles.new_buffer(UNIFORM_BUFFER, BLOCK, block(RED))
bind(buf)
draw()
check('glBufferData', gles.pixel(), rgba(RED))
gl.glBufferSubData(UNIFORM_BUFFER, 0, BLOCK, block(GREEN))
draw()
check('whole glBufferSubData', gles.pixel(), rgba(GREEN))
gl.glBufferSubData(UNIFORM_BUFFER, 64, 16, floats(0, 0, 1, 0))
draw()
check('partial glBufferSubData', gles.pixel(), (0, 255, 255, 255))
gles.map_write(UNIFORM_BUFFER, 0, block(BLUE), gles.MAP_WRITE | gles.MAP_INVALIDATE_BUFFER)
draw()
check('map, whole buffer invalidated', gles.pixel(), rgba(BLUE))
gles.map_write(UNIFORM_BUFFER, 0, floats(1, 1, 0, 1), gles.MAP_WRITE | gles.MAP_UNSYNCHRONIZED)
draw()
check('unsynchronized map', gles.pixel(), (255, 255, 0, 255))

# Updates between two draws of one batch
gl.glBufferSubData(UNIFORM_BUFFER, 0, BLOCK, block(RED))
one_batch(
    'one batch, whole glBufferSubData', lambda: gl.glBufferSubData(UNIFORM_BUFFER, 0, BLOCK, block(GREEN)), rgba(RED),
    rgba(GREEN)
)
one_batch(
    'one batch, partial glBufferSubData at the end',
    lambda: gl.glBufferSubData(UNIFORM_BUFFER, 64, 16, floats(0, 0, 1, 0)), rgba(GREEN), (0, 255, 255, 255)
)
one_batch(
    'one batch, partial glBufferSubData at the start',
    lambda: gl.glBufferSubData(UNIFORM_BUFFER, 0, 16, floats(1, 0, 0, 1)), (0, 255, 255, 255), (255, 0, 255, 255)
)
one_batch(
    'one batch, partial map', lambda: gles.map_write(UNIFORM_BUFFER, 64, floats(0, 1, 0, 0)), (255, 0, 255, 255),
    (255, 255, 0, 255)
)
one_batch(
    'one batch, unsynchronized partial map',
    lambda: gles.map_write(UNIFORM_BUFFER, 0, floats(0, 0, 0, 1), gles.MAP_WRITE | gles.MAP_UNSYNCHRONIZED), None,
    (0, 255, 0, 255)
)
for i in range(4):  # several small updates in a row, each used by one draw
    value = (i + 1) * 0.25
    gl.glBufferSubData(UNIFORM_BUFFER, 0, 16, floats(value, 0, 0, 1))
    draw(quad, i * 4, 4)
for i in range(4):
    check('one batch, update %d of 4' % (i + 1), gles.pixel(i * 4 + 1), (round((i + 1) * 63.75), 255, 0, 255))

# New storage, copies, ranges, sizes
gl.glBufferData(UNIFORM_BUFFER, BLOCK, block(BLUE), gles.DYNAMIC_DRAW)
draw()
check('glBufferData again', gles.pixel(), rgba(BLUE))
white = gles.new_buffer(gles.COPY_READ_BUFFER, BLOCK, block((1, 1, 1, 1)))
gl.glBindBuffer(UNIFORM_BUFFER, buf)
gl.glCopyBufferSubData(gles.COPY_READ_BUFFER, UNIFORM_BUFFER, 0, 0, BLOCK)
draw()
check('glCopyBufferSubData', gles.pixel(), (255, 255, 255, 255))
align = C.c_int()
gl.glGetIntegerv(0x8A34, C.byref(align))  # UNIFORM_BUFFER_OFFSET_ALIGNMENT
offset = -(-256 // align.value) * align.value
ranged = gles.new_buffer(UNIFORM_BUFFER, offset + BLOCK, bytes(offset) + block(GREEN))
gl.glBindBufferRange(UNIFORM_BUFFER, 0, ranged, offset, BLOCK)
draw()
check('glBindBufferRange at offset %d' % offset, gles.pixel(), rgba(GREEN))
one_batch(
    'one batch, partial update of a bound range',
    lambda: gl.glBufferSubData(UNIFORM_BUFFER, offset + 64, 16, floats(1, 0, 0, 0)), rgba(GREEN), (255, 255, 0, 255)
)
large = gles.new_buffer(UNIFORM_BUFFER, 65536, block(RED) + bytes(65536 - BLOCK))
gl.glBindBufferRange(UNIFORM_BUFFER, 0, large, 0, BLOCK)
draw()
check('64 KiB buffer', gles.pixel(), rgba(RED))
one_batch(
    'one batch, partial update of a 64 KiB buffer',
    lambda: gl.glBufferSubData(UNIFORM_BUFFER, 64, 16, floats(0, 0, 1, 0)), rgba(RED), (255, 0, 255, 255)
)
fresh = gles.new_buffer(UNIFORM_BUFFER, BLOCK, block(GREEN))
bind(fresh)
for _ in range(3):
    draw()
check('buffer filled once, drawn three times', gles.pixel(), rgba(GREEN))

# Draws that must not push. Each starts from a draw that pushes; the driver's log must then show it leaving
# the pushing variant at the draw in question, and returning to it at the next good one.
switch = report.check_switch
good = gles.new_buffer(UNIFORM_BUFFER, BLOCK, block(GREEN))  # stays untouched: always fit to push from
bind(fresh)
switch(
    'range shorter than the block',
    lambda: (gl.glBindBufferRange(UNIFORM_BUFFER, 0, fresh, 0, 16), draw()),
    'off',
    may_reject=True
)
switch('whole buffer after a short range', lambda: (bind(fresh), draw()), 'on')
switch('no buffer bound', lambda: (gl.glBindBufferBase(UNIFORM_BUFFER, 0, 0), culled()), 'off', may_reject=True)
switch('buffer bound again', lambda: (bind(fresh), draw()), 'on')
check('after draws with a short range and with no buffer', gles.pixel(), rgba(GREEN))
switch(
    'buffer too large to push from', lambda: (gl.glBindBufferRange(UNIFORM_BUFFER, 0, large, 0, BLOCK), draw()), 'off'
)
check('buffer too large to push from (colour)', gles.pixel(), (255, 0, 255, 255))
switch('small buffer after a large one', lambda: (bind(fresh), draw()), 'on')
report.gl_error('single-block steps')

# A change of primitive type makes the driver choose the fragment shader variant again inside the draw
both = gles.link_program(VS_BOTH, FS_BLOCK, bindings=[('Blk', 0)])
bind(buf)
for colour in (RED, BLUE, GREEN, (1, 1, 0, 1)):  # the second pass meets variants that already exist
    gl.glBufferSubData(UNIFORM_BUFFER, 0, BLOCK, block(colour))
    points = colour in (BLUE, (1, 1, 0, 1))
    gl.glViewport(0, 0, gles.SIZE, gles.SIZE)
    gl.glUseProgram(both)
    gl.glDrawArrays(0 if points else 4, 3 if points else 0, 1 if points else 3)
    check('%s after an update' % ('points' if points else 'triangles'), gles.pixel(8, 8), rgba(colour))
gl.glBufferSubData(UNIFORM_BUFFER, 64, 16, floats(0, 0, 1, 0))
gl.glDrawArrays(0, 3, 1)
check('points after a partial update', gles.pixel(8, 8), (255, 255, 255, 255))
gl.glBufferSubData(UNIFORM_BUFFER, 0, BLOCK, block(RED))
report.gl_error('primitive change steps')

# Shader switches with the buffer left bound
bind(buf)
gl.glBufferSubData(UNIFORM_BUFFER, 0, BLOCK, block(RED))
draw(quad, 0, HALF)
draw(swapped, HALF, HALF)
check('two pushing shaders, one buffer (first)', gles.pixel(LEFT), rgba(RED))
check('two pushing shaders, one buffer (second)', gles.pixel(RIGHT), rgba(BLUE))
gl.glUseProgram(plain)
gl.glUniform4f(gl.glGetUniformLocation(plain, b'u'), 1, 1, 0, 1)
draw(plain, 0, HALF)
gl.glBufferSubData(UNIFORM_BUFFER, 0, 16, floats(0, 1, 0, 1))
draw(swapped, HALF, HALF)
check('shader without blocks, then update, then pushing shader (first)', gles.pixel(LEFT), (255, 255, 0, 255))
check('shader without blocks, then update, then pushing shader (second)', gles.pixel(RIGHT), rgba(GREEN))

# Two blocks on two binding points
first = gles.new_buffer(UNIFORM_BUFFER, 16, floats(1, 0, 0, 1))
second = gles.new_buffer(UNIFORM_BUFFER, 16, floats(0, 1, 0, 0))
bind(first, 1)
bind(second, 2)
draw(two)
check('two blocks', gles.pixel(), (255, 255, 0, 255))
one_batch(
    'one batch, second of two blocks updated', lambda: gl.glBufferSubData(UNIFORM_BUFFER, 0, 16, floats(0, 0, 1, 0)),
    (255, 255, 0, 255), (255, 0, 255, 255), two
)
gl.glBindBufferBase(UNIFORM_BUFFER, 2, 0)
culled(two)
gl.glFinish()
gl.glGetError()
bind(second, 2)
draw(two)
check('two blocks, after a draw with one of them unbound', gles.pixel(), (255, 0, 255, 255))

# Constant and variable offsets into one block
entries = gles.new_buffer(UNIFORM_BUFFER, 64, floats(0, 0, 0, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0))
bind(entries, 3)
gl.glUseProgram(table)
which = gl.glGetUniformLocation(table, b'which')
for i, colour in enumerate((RED, GREEN, BLUE)):
    gl.glUniform1i(which, i)
    draw(table)
    check('variable offset %d into a pushed block' % i, gles.pixel(), rgba(colour))
gl.glUniform1i(which, 1)
one_batch(
    'one batch, entry read at a variable offset updated',
    lambda: gl.glBufferSubData(UNIFORM_BUFFER, 32, 16, floats(1, 1, 0, 0)), rgba(GREEN), (255, 255, 0, 255), table
)

# A block read by the vertex shader
tinted = gles.new_buffer(UNIFORM_BUFFER, 16, floats(1, 0, 0, 1))
bind(tinted, 4)
draw(tint)
check('vertex shader block', gles.pixel(), rgba(RED))
one_batch(
    'one batch, vertex shader block updated', lambda: gl.glBufferSubData(UNIFORM_BUFFER, 0, 16, floats(0, 0, 1, 1)),
    rgba(RED), rgba(BLUE), tint
)
report.gl_error('multi-block steps')

# The GPU writes the buffer through transform feedback, then it is read as a uniform buffer
bind(fresh)
gl.glBindBufferBase(UNIFORM_BUFFER, 0, 0)
gles.capture(capture, fresh)
bind(good)
draw()
switch('buffer the GPU has written', lambda: (bind(fresh), draw()), 'off')
check('after a GPU write', gles.pixel(), (255, 0, 255, 255))
gl.glBufferSubData(UNIFORM_BUFFER, 0, 16, floats(0, 1, 0, 1))
draw()
check('CPU update after a GPU write', gles.pixel(), rgba(GREEN))
gl.glBindBufferBase(UNIFORM_BUFFER, 0, 0)
gl.glBindBuffer(gles.FEEDBACK_BUFFER, fresh)
gl.glBufferSubData(gles.FEEDBACK_BUFFER, 0, 16, floats(0, 0, 1, 1))
gles.capture(capture, fresh)
bind(fresh)
draw()
check('GPU write and use in one batch', gles.pixel(), (255, 0, 255, 255))
report.gl_error('GPU write steps')

# A compute shader writes the end of a buffer no upload has touched; the first upload then covers only
# the start. The draw must see both.
STORAGE_BUFFER = 0x90D2
if gles.version() < (3, 1):
    report.skip('compute write before the first upload', 'needs GLES 3.1')
elif 64 % gles.integer(0x90DF):  # SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT
    report.skip('compute write before the first upload', 'storage buffer offset 64 is not aligned here')
else:
    writer = gl.glCreateProgram()
    gl.glAttachShader(writer, gles.compile_shader(0x91B9, CS_TAIL))
    gl.glLinkProgram(writer)
    if not gles.integer(0x8B82, writer):  # LINK_STATUS
        gles.fail('compute program link failed')
    for mapped in (False, True):
        how = 'mapped write' if mapped else 'partial upload'
        tail = gles.new_buffer(UNIFORM_BUFFER, BLOCK)
        gl.glBindBufferRange(STORAGE_BUFFER, 1, tail, 64, 16)
        gl.glUseProgram(writer)
        gl.glDispatchCompute(1, 1, 1)
        gl.glMemoryBarrier(0x200 | 0x4)  # BUFFER_UPDATE | UNIFORM
        gl.glFinish()
        gl.glBindBufferBase(STORAGE_BUFFER, 1, 0)
        gl.glBindBuffer(UNIFORM_BUFFER, tail)
        if mapped:
            gles.map_write(UNIFORM_BUFFER, 0, floats(1, 0, 0, 1))
        else:
            gl.glBufferSubData(UNIFORM_BUFFER, 0, 16, floats(1, 0, 0, 1))
        bind(good)
        draw()
        switch('%s after a compute write' % how, lambda: (bind(tail), draw()), 'off')
        check('%s after a compute write (colour)' % how, gles.pixel(), (255, 0, 255, 255))
    report.gl_error('compute write steps')

# A persistently mapped buffer can change at any time without the driver being told
if gles.has_extension('GL_EXT_buffer_storage'):
    buffer_storage = gles.extension_function('glBufferStorageEXT', None, C.c_uint, C.c_ssize_t, C.c_void_p, C.c_uint)
    persistent = C.c_uint()
    gl.glGenBuffers(1, C.byref(persistent))
    gl.glBindBuffer(UNIFORM_BUFFER, persistent)
    buffer_storage(UNIFORM_BUFFER, BLOCK, block(RED), gles.MAP_WRITE | gles.MAP_PERSISTENT)
    ptr = gl.glMapBufferRange(UNIFORM_BUFFER, 0, BLOCK, gles.MAP_WRITE | gles.MAP_PERSISTENT | 0x10)  # FLUSH_EXPLICIT
    if not ptr:
        gles.fail('persistent glMapBufferRange failed')
    bind(good)
    draw()
    gl.glBindBuffer(UNIFORM_BUFFER, persistent)
    switch('persistently mapped buffer', lambda: (gl.glBindBufferBase(UNIFORM_BUFFER, 0, persistent), draw()), 'off')
    check('persistently mapped buffer (colour)', gles.pixel(), rgba(RED))
    C.memmove(ptr, block(GREEN), BLOCK)
    gl.glFlushMappedBufferRange(UNIFORM_BUFFER, 0, BLOCK)
    draw()
    check('persistently mapped buffer, written while mapped', gles.pixel(), rgba(GREEN))
    report.gl_error('persistent mapping steps')
else:
    report.skip('persistent mapping', 'no GL_EXT_buffer_storage')

report.check_pushed()
report.finish()
