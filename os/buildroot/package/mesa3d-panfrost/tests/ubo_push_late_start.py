#!/usr/bin/env python3
"""Uniform buffers that exist before the first shader reading a uniform block is created, and contexts
that share buffers and programs, must give the same results as a single context that starts with such
a shader.

usage: python3 ubo_push_late_start.py"""
import gles
from gles import BLUE, GREEN, RED, UNIFORM_BUFFER, floats, gl, rgba

BLOCK = 80
HALF = gles.SIZE // 2

FS_BLOCK = """#version 300 es
precision highp float;
layout(std140) uniform Blk { vec4 color; vec4 pad[3]; vec4 second; };
out vec4 o;
void main() { o = color + second; }"""
FS_PLAIN = """#version 300 es
precision highp float;
uniform vec4 u;
out vec4 o;
void main() { o = u; }"""


def block(colour, second=(0, 0, 0, 0)):
    return floats(*colour) + bytes(48) + floats(*second)


def use(buf):
    gl.glBindBuffer(UNIFORM_BUFFER, buf)
    gl.glBindBufferBase(UNIFORM_BUFFER, 0, buf)


dpy, cfg = gles.open_display()
first = gles.create_context(dpy, cfg)
idle = gles.create_context(dpy, cfg, first)  # exists throughout, used once below
gles.make_current(dpy, first)
gles.report_renderer()
texture = gles.new_texture()
gles.bind_target(texture)
report = gles.Report()
check = report.check

# Part 1: everything here exists and is used before any shader reads a uniform block
plain = gles.link_program(gles.VS_FULL, FS_PLAIN)
capture = gles.link_program(gles.VS_CAPTURE, gles.FS_BLACK, feedback='cap')
untouched = gles.new_buffer(UNIFORM_BUFFER, BLOCK, block(RED))
mapped = gles.new_buffer(UNIFORM_BUFFER, BLOCK, block(RED))
part_mapped = gles.new_buffer(UNIFORM_BUFFER, BLOCK, block(RED, (0, 0, 1, 0)))
gpu_written = gles.new_buffer(UNIFORM_BUFFER, BLOCK, block(GREEN))
other_target = gles.new_buffer(gles.COPY_READ_BUFFER, BLOCK, block(BLUE))
never_updated = gles.new_buffer(UNIFORM_BUFFER, BLOCK, block(GREEN))
gl.glUseProgram(plain)
gl.glUniform4f(gl.glGetUniformLocation(plain, b'u'), 1, 1, 0, 1)
gles.draw(plain)
check('shader without blocks, before any shader with one', gles.pixel(), (255, 255, 0, 255))
gles.capture(capture, gpu_written)
report.gl_error('part 1')

# The first shader that reads a uniform block appears now
quad = gles.link_program(gles.VS_FULL, FS_BLOCK, bindings=[('Blk', 0)])


def draw(x=0, width=gles.SIZE):
    gles.draw(quad, x, width)


# The idle context predates that shader and has done nothing since; until it has, nothing may be pushed
early = gles.new_buffer(UNIFORM_BUFFER, BLOCK, block(BLUE))
gl.glBindBufferBase(UNIFORM_BUFFER, 0, early)
draw()
check('new buffer while an older context is idle', gles.pixel(), rgba(BLUE))
gl.glBufferSubData(UNIFORM_BUFFER, 0, BLOCK, block(RED))
draw(0, HALF)
gl.glBufferSubData(UNIFORM_BUFFER, 64, 16, floats(0, 1, 0, 0))
draw(HALF, HALF)
check('updated while an older context is idle (before)', gles.pixel(1), rgba(RED))
check('updated while an older context is idle (after)', gles.pixel(HALF + 4), (255, 255, 0, 255))
if 'Mali' in gles.renderer():
    report.record(
        'nothing pushed while an older context is idle', 'words from application UBOs' not in gles.driver_log()
    )
gl.glFinish()
gles.make_current(dpy, idle)
gl.glFlush()
gles.make_current(dpy, first)

use(untouched)
draw()
check('old buffer, untouched', gles.pixel(), rgba(RED))
gl.glBufferSubData(UNIFORM_BUFFER, 64, 16, floats(0, 0, 1, 0))
draw()
check('old buffer, partial update', gles.pixel(), (255, 0, 255, 255))
gl.glBufferSubData(UNIFORM_BUFFER, 0, BLOCK, block(GREEN))
draw()
check('old buffer, whole update', gles.pixel(), rgba(GREEN))
gl.glBufferSubData(UNIFORM_BUFFER, 64, 16, floats(0, 0, 1, 0))
draw()
check('partial update after whole', gles.pixel(), (0, 255, 255, 255))
use(mapped)
gles.map_write(UNIFORM_BUFFER, 0, block(BLUE), gles.MAP_WRITE | gles.MAP_INVALIDATE_BUFFER)
draw()
check('old buffer, map with the whole buffer invalidated', gles.pixel(), rgba(BLUE))
use(part_mapped)
gles.map_write(UNIFORM_BUFFER, 0, floats(0, 1, 0, 1), length=BLOCK)  # unwritten bytes must survive
draw()
check('old buffer, whole range mapped, part written', gles.pixel(), (0, 255, 255, 255))
use(gpu_written)
draw()
check('old buffer written by the GPU', gles.pixel(), (255, 0, 255, 255))
gl.glBufferSubData(UNIFORM_BUFFER, 0, BLOCK, block(GREEN))
draw()
check('then whole CPU update', gles.pixel(), rgba(GREEN))
use(other_target)
draw()
check('buffer created on another target', gles.pixel(), rgba(BLUE))
gl.glBufferSubData(UNIFORM_BUFFER, 0, BLOCK, block(RED))
draw()
check('then whole update', gles.pixel(), rgba(RED))
use(never_updated)
draw()
draw()
check('old buffer, never updated, drawn twice', gles.pixel(), rgba(GREEN))
shared = gles.new_buffer(UNIFORM_BUFFER, BLOCK, block(BLUE))
gl.glBindBufferBase(UNIFORM_BUFFER, 0, shared)
draw()
check('new buffer after the shader', gles.pixel(), rgba(BLUE))
report.gl_error('part 2')
gl.glFinish()

# Part 2: a second context sharing buffers and programs; it never creates a shader itself
second = gles.create_context(dpy, cfg, first)


def in_first():
    gles.make_current(dpy, first)


def in_second():
    gles.make_current(dpy, second)


in_second()
gles.bind_target(texture)
use(shared)
draw()
check('second context draws a shared buffer', gles.pixel(), rgba(BLUE))
gl.glBufferSubData(UNIFORM_BUFFER, 0, BLOCK, block(RED))
draw()
check('second context updates and draws', gles.pixel(), rgba(RED))
gl.glFinish()
in_first()
use(shared)
draw()
check('first context sees the whole update', gles.pixel(), rgba(RED))
in_second()
use(shared)
gl.glBufferSubData(UNIFORM_BUFFER, 64, 16, floats(0, 1, 0, 0))
gl.glFinish()
in_first()
use(shared)
draw()
check('first context sees a partial update', gles.pixel(), (255, 255, 0, 255))
in_second()
use(shared)
gles.map_write(UNIFORM_BUFFER, 0, block(GREEN), gles.MAP_WRITE | gles.MAP_INVALIDATE_BUFFER)
gl.glFinish()
in_first()
use(shared)
draw()
check('first context sees a map write', gles.pixel(), rgba(GREEN))
gl.glBufferSubData(UNIFORM_BUFFER, 0, BLOCK, block(BLUE))
gl.glFinish()
in_second()
use(shared)
draw()
check('second context sees the first context\'s update', gles.pixel(), rgba(BLUE))
late = gles.new_buffer(UNIFORM_BUFFER, BLOCK, block(RED))
gl.glBindBufferBase(UNIFORM_BUFFER, 0, late)
draw()
check('buffer created in the second context', gles.pixel(), rgba(RED))
gl.glFinish()
in_first()
use(late)
draw()
check('used in the first', gles.pixel(), rgba(RED))
in_second()
use(late)
gl.glBufferSubData(UNIFORM_BUFFER, 0, 16, floats(0, 1, 0, 1))
gl.glFinish()
in_first()
use(late)
draw()
check('updated in the second, drawn in the first', gles.pixel(), rgba(GREEN))

report.gl_error('part 3')

# Part 3: one context uses the ordinary shader variant, the other makes the pushing variant of the same
# program, and the first goes on drawing without binding anything again
third = gles.create_context(dpy, cfg, first)
large = gles.new_buffer(UNIFORM_BUFFER, 65536, block(RED) + bytes(65536 - BLOCK))  # too large to push from
gl.glBindBufferRange(UNIFORM_BUFFER, 0, large, 0, BLOCK)
fresh = gles.link_program(gles.VS_FULL, FS_BLOCK, bindings=[('Blk', 0)])
gles.draw(fresh)
check('ordinary variant in the first context', gles.pixel(), rgba(RED))
small = gles.new_buffer(UNIFORM_BUFFER, BLOCK, block(GREEN))
gl.glFinish()
gles.make_current(dpy, third)
gles.bind_target(texture)
filler = [gles.new_buffer(UNIFORM_BUFFER, 4096, bytes(4096)) for _ in range(64)]
gl.glBindBufferBase(UNIFORM_BUFFER, 0, small)
gles.draw(fresh)
check('pushing variant made in another context', gles.pixel(), rgba(GREEN))
gl.glFinish()
in_first()
for _ in range(3):
    gles.draw(fresh, 0, HALF)
    gles.draw(fresh, HALF, HALF)
check('first context draws again without binding anything', gles.pixel(), rgba(RED))
report.gl_error('part 4')

report.check_pushed()
report.finish()
