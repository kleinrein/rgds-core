#!/usr/bin/env python3
"""GPU writes to a buffer followed by a CPU write to the same bytes: the CPU values must be the ones left.

The driver records which bytes of a buffer hold data. A CPU write to bytes outside that record maps
them without waiting for the GPU; if the record misses a GPU write, that write lands after the CPU's.
The GPU jobs here are slow on purpose, so a missed wait shows.

Covers shader storage buffers bound at offset zero and at a non-zero offset, and a transform feedback
target at a non-zero offset written by one draw and by two, the second appending to the first."""
import array
import ctypes as C

import gles
from gles import gl

STORAGE, FEEDBACK = 0x90D2, 0x8C8E
DYNAMIC_COPY = 0x88EA
MAP_READ = 0x1
WORDS = 65536  # words written by each compute dispatch
POINTS = 4096  # words written by each transform feedback draw
GUARD = 24576  # bytes before and after the feedback range
ROUNDS = 4000
CPU, UNTOUCHED = 0x11111111, 0x22222222

CS = """#version 310 es
layout(local_size_x = 64) in;
layout(std430, binding = 0) buffer B { uint v[]; };
uniform uint rounds;
void main() {
    uint i = gl_GlobalInvocationID.x;
    uint x = i;
    for (uint r = 0u; r < rounds; r++)
        x = x * 1664525u + 1013904223u;
    v[i] = 0xC0000000u | (x & 0xffffu);
}"""
VS = """#version 300 es
uniform uint rounds;
uniform uint first;
uniform uint one;
flat out uint cap;
void main() {
    // The loop leaves x unchanged, which the compiler cannot know
    uint x = uint(gl_VertexID);
    for (uint r = 0u; r < rounds; r++)
        x = x * one + (one - 1u);
    cap = 0xC0000000u | ((first + x) & 0xffffu);
    gl_Position = vec4(0.0, 0.0, 0.0, 1.0);
    gl_PointSize = 1.0;
}"""


def words(value, count):
    return array.array('I', [value]) * count


def read_words(target, offset, count):
    ptr = gl.glMapBufferRange(target, offset, count * 4, MAP_READ)
    if not ptr:
        gles.fail('glMapBufferRange for reading failed, error 0x%x' % gl.glGetError())
    got = array.array('I', C.string_at(ptr, count * 4))
    gl.glUnmapBuffer(target)
    return got


def describe(got, want):
    wrong = [i for i, (a, b) in enumerate(zip(got, want)) if a != b]
    if not wrong:
        return ''
    return '%d of %d words differ, first at %d: 0x%08x want 0x%08x' % (
        len(wrong), len(want), wrong[0], got[wrong[0]], want[wrong[0]]
    )


def storage_checks(report):
    prog = gl.glCreateProgram()
    gl.glAttachShader(prog, gles.compile_shader(0x91B9, CS))
    gl.glLinkProgram(prog)
    if not gles.integer(0x8B82, prog):
        gles.fail('compute program link failed')
    gl.glUseProgram(prog)
    gl.glUniform1ui(gl.glGetUniformLocation(prog, b'rounds'), ROUNDS)
    size = WORDS * 4
    cpu = words(CPU, WORDS)
    for rep in range(6):
        offset = size if rep & 1 else 0
        if offset % gles.integer(0x90DF):  # SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT
            report.skip('storage buffer at offset %d' % offset, 'offset is not aligned here')
            continue
        buf = gles.new_buffer(STORAGE, 2 * size, None, DYNAMIC_COPY)
        gl.glBindBufferRange(STORAGE, 0, buf, offset, size)
        gl.glDispatchCompute(WORDS // 64, 1, 1)
        gl.glMemoryBarrier(0x200)  # BUFFER_UPDATE_BARRIER_BIT
        gles.map_write(STORAGE, offset, cpu.tobytes())
        gl.glFinish()
        got = read_words(STORAGE, offset, WORDS)
        detail = describe(got, cpu)
        report.record(
            'storage buffer at offset %d, CPU write after compute, round %d' % (offset, rep // 2), not detail, detail
        )
        gl.glDeleteBuffers(1, C.byref(buf))
    report.gl_error('storage buffer steps')


def feedback_draws(prog, draws=2):
    """Draws in one transform feedback; the second appends after the first."""
    gl.glEnable(0x8C89)  # RASTERIZER_DISCARD
    gl.glBeginTransformFeedback(0)
    for first in (0, POINTS)[:draws]:
        gl.glUniform1ui(gl.glGetUniformLocation(prog, b'first'), first)
        gl.glDrawArrays(0, 0, POINTS)
    gl.glEndTransformFeedback()
    gl.glDisable(0x8C89)


def feedback_checks(report):
    prog = gles.link_program(VS, gles.FS_BLACK, feedback='cap')
    gl.glUseProgram(prog)
    gl.glUniform1ui(gl.glGetUniformLocation(prog, b'one'), 1)
    size = 2 * POINTS * 4
    gpu = array.array('I', [0xC0000000 | i for i in range(2 * POINTS)])
    guard = words(UNTOUCHED, GUARD // 4)

    # Both draws land where they should and nothing around them changes
    gl.glUniform1ui(gl.glGetUniformLocation(prog, b'rounds'), 0)
    whole = words(UNTOUCHED, (2 * GUARD + size) // 4)
    buf = gles.new_buffer(FEEDBACK, len(whole) * 4, whole.tobytes(), DYNAMIC_COPY)
    gl.glBindBufferRange(FEEDBACK, 0, buf, GUARD, size)
    feedback_draws(prog)
    gl.glFinish()
    got = read_words(FEEDBACK, 0, len(whole))
    detail = describe(got, guard + gpu + guard)
    report.record('feedback at a non-zero offset: first draw, appended draw, bytes around them', not detail, detail)
    gl.glDeleteBuffers(1, C.byref(buf))

    # A CPU write after slow feedback draws; only the bytes before the range were ever uploaded
    gl.glUniform1ui(gl.glGetUniformLocation(prog, b'rounds'), ROUNDS)
    cpu = words(CPU, size // 4)
    for rep in range(4):
        draws = 1 + (rep & 1)
        buf = gles.new_buffer(FEEDBACK, 2 * GUARD + size, None, DYNAMIC_COPY)
        gl.glBufferSubData(FEEDBACK, 0, GUARD, guard.tobytes())
        gl.glBindBufferRange(FEEDBACK, 0, buf, GUARD, size)
        feedback_draws(prog, draws)
        gl.glBindBufferBase(FEEDBACK, 0, 0)
        gl.glBindBuffer(FEEDBACK, buf)
        gles.map_write(FEEDBACK, GUARD, cpu.tobytes())
        gl.glFinish()
        got = read_words(FEEDBACK, 0, (GUARD + size) // 4)
        detail = describe(got, guard + cpu)
        report.record(
            'feedback at a non-zero offset, CPU write after %d draw(s), round %d' % (draws, rep // 2), not detail,
            detail
        )
        gl.glDeleteBuffers(1, C.byref(buf))
    report.gl_error('feedback steps')


def main():
    dpy, cfg = gles.open_display()
    gles.make_current(dpy, gles.create_context(dpy, cfg))
    gles.report_renderer()
    gles.bind_target(gles.new_texture())
    report = gles.Report()
    if gles.version() < (3, 1):
        report.skip('storage buffer checks', 'needs GLES 3.1')
    else:
        storage_checks(report)
    feedback_checks(report)
    report.finish()


if __name__ == '__main__':
    main()
