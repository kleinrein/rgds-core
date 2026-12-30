#!/usr/bin/env python3
"""Two contexts on two threads upload to different parts of one uniform buffer at the same time. After both have
finished, a draw in either context must see both parts.

The first check holds one upload inside the driver: the buffer is in use by a slow draw, so glBufferSubData waits for
the GPU, and the other thread maps, writes and unmaps its own part during that wait. A try counts only if the whole
mapping fell inside the call. The second starts both threads together on buffers that have storage and no contents.

usage: python3 ubo_push_two_writers.py [rounds of the second check, default 300]"""
import ctypes as C
import queue
import sys
import threading
import time

import gles
from gles import COPY_READ_BUFFER, UNIFORM_BUFFER, floats, gl

BLOCK = 80
WAIT = 0.05  # seconds the slow draw should take; the kernel stops a job after half a second
OVERLAPS, TRIES = 5, 40
LIMIT = 30  # seconds before a stuck thread fails the run

FS_BLOCK = """#version 300 es
precision highp float;
layout(std140) uniform Blk { vec4 color; vec4 pad[3]; vec4 second; };
out vec4 o;
void main() { o = color + second; }"""
# Reads the block at an offset that is not constant, so the GPU reads the buffer itself
FS_SLOW = """#version 300 es
precision highp float;
precision highp int;
layout(std140) uniform Blk { vec4 data[5]; };
uniform int count;
out vec4 o;
void main() {
    vec4 sum = vec4(0.0);
    for (int i = 0; i < count; i++) sum = sum * 0.5 + data[(i + int(gl_FragCoord.x)) % 5];
    o = sum;
}"""

rounds = int(sys.argv[1]) if len(sys.argv) > 1 else 300
if rounds < 1:
    gles.fail('the number of rounds must be positive')
dpy, cfg = gles.open_display()
here = gles.create_context(dpy, cfg)
there = gles.create_context(dpy, cfg, here)
report = gles.Report()


class Other:
    """The second context, on its own thread; run() starts a job there and wait() returns its result."""
    def __init__(self):
        self.jobs, self.results = queue.Queue(), queue.Queue()
        threading.Thread(target=self.loop, daemon=True).start()

    def loop(self):
        gles.make_current(dpy, there)
        gles.bind_target(gles.new_texture())
        while True:
            job = self.jobs.get()
            try:
                self.results.put((job(), None))
            except BaseException as problem:  # reported by the main thread
                self.results.put((None, problem))

    def run(self, job):
        self.jobs.put(job)

    def wait(self):
        try:
            value, problem = self.results.get(timeout=LIMIT)
        except queue.Empty:
            gles.fail('the second thread did not finish')
        if problem:
            gles.fail('second thread: %s' % problem)
        return value


gles.make_current(dpy, here)
gles.report_renderer()
gles.bind_target(gles.new_texture())
quad = gles.link_program(gles.VS_FULL, FS_BLOCK, bindings=[('Blk', 0)])
slow = gles.link_program(gles.VS_FULL, FS_SLOW, bindings=[('Blk', 0)])
other = Other()


def colours(k):
    """The two parts of round k, and the pixel they add up to."""
    red, green, blue = (k * 37 + 11) % 256, (k * 91 + 5) % 256, (k * 53 + 7) % 256
    return floats(red / 255, green / 255, 0, 1), floats(0, 0, blue / 255, 0), (red, green, blue, 255)


def drawn(buf):
    gl.glBindBufferBase(UNIFORM_BUFFER, 0, buf)
    gles.draw(quad)
    return gles.pixel()


def both_draw(buf):
    """The pixel each context draws, after both have finished their uploads."""
    other.run(gl.glFinish)
    other.wait()
    gl.glFinish()
    other.run(lambda: drawn(buf))
    return other.wait(), drawn(buf)


def right(got, want):
    return all(abs(a - b) <= 1 for pixel in got for a, b in zip(pixel, want))


def slow_draw(buf, count):
    gl.glBindBufferBase(UNIFORM_BUFFER, 0, buf)
    gl.glUseProgram(slow)
    gl.glUniform1i(gl.glGetUniformLocation(slow, b'count'), count)
    gles.draw(slow)


def calibrate(buf):
    """A loop count that keeps the GPU busy for about WAIT."""
    slow_draw(buf, 1)  # builds the shader
    gl.glFinish()
    count = 256
    while True:
        started = time.monotonic()
        slow_draw(buf, count)
        gl.glFinish()
        if time.monotonic() - started >= WAIT or count >= 1 << 24:
            return count
        count *= 2


def map_second(buf, data):
    """Write the second part through a mapping that does not wait for the GPU; return when it began and ended."""
    gl.glBindBuffer(COPY_READ_BUFFER, buf)
    time.sleep(WAIT / 5)  # let the other thread get into its upload
    began = time.monotonic()
    gles.map_write(COPY_READ_BUFFER, 64, data, gles.MAP_WRITE | gles.MAP_UNSYNCHRONIZED)
    return began, time.monotonic()


def held_upload():
    buf = gles.new_buffer(UNIFORM_BUFFER, BLOCK, bytes(BLOCK))
    count = calibrate(buf)
    both_draw(buf)  # every shader variant exists before the race
    overlaps = wrong = 0
    detail = ''
    for k in range(TRIES):
        first, second, want = colours(k)
        slow_draw(buf, count)
        gl.glBindBuffer(UNIFORM_BUFFER, buf)
        other.run(lambda: map_second(buf, second))
        began = time.monotonic()
        gl.glBufferSubData(UNIFORM_BUFFER, 0, 16, first)
        ended = time.monotonic()
        mapped, unmapped = other.wait()
        error = gl.glGetError()  # the upload is refused if the mapping came first
        got = both_draw(buf)
        if error or not began < mapped < unmapped < ended:
            continue
        overlaps += 1
        if not right(got, want):
            wrong += 1
            detail = ', drew %s want %s' % (got, want)
        if overlaps == OVERLAPS:
            break
    name = 'a mapping while another upload waits for the GPU'
    if overlaps < OVERLAPS and not wrong and not gles.on_panfrost():
        report.skip(name, 'this driver does not wait in glBufferSubData')
        return
    report.record(
        name, overlaps == OVERLAPS and not wrong,
        '%d wrong of %d overlapping, %d wanted%s' % (wrong, overlaps, OVERLAPS, detail)
    )


def empty_buffers():
    """Both threads make the first upload to a buffer at once; how each uploads changes from round to round."""
    start = threading.Barrier(2)

    def upload(target, buf, offset, data, mapped):
        gl.glBindBuffer(target, buf)
        start.wait(LIMIT)
        # A buffer has one mapping at a time: at most one side maps, and GL may refuse the side that comes second
        if mapped:
            ptr = gl.glMapBufferRange(target, offset, 16, gles.MAP_WRITE)
            if ptr:
                C.memmove(ptr, data, 16)
                gl.glUnmapBuffer(target)
        else:
            gl.glBufferSubData(target, offset, 16, data)
        return gl.glGetError()

    wrong = refused = 0
    detail = ''
    for k in range(rounds):
        first, second, want = colours(k)
        buf = gles.new_buffer(UNIFORM_BUFFER, BLOCK)
        gl.glFinish()
        other.run(lambda: upload(COPY_READ_BUFFER, buf, 64, second, k % 3 == 1))
        error = upload(UNIFORM_BUFFER, buf, 0, first, k % 3 == 2)
        if other.wait() or error:
            refused += 1
        else:
            got = both_draw(buf)
            if not right(got, want):
                wrong += 1
                detail = detail or ', first drew %s want %s' % (got, want)
        gl.glDeleteBuffers(1, C.byref(buf))
    report.record(
        'two first uploads at once', not wrong and refused <= rounds * 2 // 3,
        '%d wrong, %d refused by GL, of %d%s' % (wrong, refused, rounds, detail)
    )


held_upload()
empty_buffers()
report.gl_error('the end')
report.check_pushed()
report.finish()
