#!/usr/bin/env python3
"""One thread creates, fills, draws with and deletes uniform buffers without pause while another thread,
in a second context of the same share group, creates the first shader that reads a uniform block. Every
buffer, whenever it was created or filled relative to that moment, must draw with the values written to
it.

A process can see that moment only once, so each round is a new process with a time limit. A round fails
unless a buffer was created before glLinkProgram was called, another wholly between that call and its
return, and more afterwards, and, on Panfrost, unless the driver's log shows the shader pushing its
uniform block (or not, when that is switched off). Where linking is too quick for a buffer to fit inside
the call, as on a fast software renderer, the round fails as "no overlap".

usage: python3 ubo_push_threads.py [rounds]           run rounds (default 20) with random delays
       python3 ubo_push_threads.py --round DELAY_MS   one round"""
import ctypes as C
import os
import random
import subprocess
import sys
import threading
import time

BLOCK = 80
EXTRA = 40  # buffers still created after the shader exists
MAX_BUFFERS = 20000
TIME_LIMIT = 20.0  # for the two threads of a round
ROUND_LIMIT = 60.0  # for a whole round, enforced by the parent

FS_BLOCK = """#version 300 es
precision highp float;
layout(std140) uniform Blk { vec4 color; vec4 pad[3]; vec4 second; };
out vec4 o;
void main() { o = color + second; }"""
FS_PLAIN = """#version 300 es
precision highp float;
out vec4 o;
void main() { o = vec4(0.5); }"""


def run_rounds(rounds):
    if rounds < 1:
        print('RESULT FAIL the number of rounds must be positive', flush=True)
        return 1
    failed = 0
    notes = []  # renderer and skipped checks, reported once
    for _ in range(rounds):
        delay = '%.1f' % random.uniform(0, 30)
        command = [sys.executable, __file__, '--round', delay]
        try:
            done = subprocess.run(command, capture_output=True, text=True, timeout=ROUND_LIMIT)
        except subprocess.TimeoutExpired:
            failed += 1
            print('RESULT FAIL round with delay_ms %s still running after %d s' % (delay, ROUND_LIMIT), flush=True)
            continue
        lines = done.stdout.strip().splitlines() or ['no output']
        line = lines[-1]
        for note in lines[:-1]:
            if note.startswith(('RENDERER', 'DRIVER', 'SKIP')) and note not in notes:
                notes.append(note)
                print(note, flush=True)
        if done.returncode:
            failed += 1
            print(line, done.stderr.strip()[-400:], flush=True)
    print('RESULT', 'FAIL' if failed else 'PASS', rounds - failed, 'of', rounds, 'rounds', flush=True)
    return 1 if failed else 0


def run_round(delay_ms):
    import gles
    from gles import UNIFORM_BUFFER, floats, gl

    dpy, cfg = gles.open_display()
    drawing = gles.create_context(dpy, cfg)
    compiling = gles.create_context(dpy, cfg, drawing)
    linking, linked, finished = threading.Event(), threading.Event(), threading.Event()
    worker = {}

    def first_shader():
        try:
            gles.make_current(dpy, compiling)
            time.sleep(delay_ms / 1000)
            worker['program'] = gles.link_program(
                gles.VS_FULL, FS_BLOCK, bindings=[('Blk', 0)], around_link=(linking.set, linked.set)
            )
            gl.glFinish()
            worker['error'] = gl.glGetError()
        except BaseException as problem:  # reported by the main thread
            worker['problem'] = problem
        finally:
            finished.set()

    gles.make_current(dpy, drawing)
    gles.bind_target(gles.new_texture())
    gl.glViewport(0, 0, gles.SIZE, gles.SIZE)
    plain = gles.link_program(gles.VS_FULL, FS_PLAIN)

    def fill(k):
        """Create one buffer in one of four ways; return it with the colour it must draw."""
        colour = ((k * 37) % 256, (k * 91) % 256, (k * 53) % 256, 255)
        first = floats(colour[0] / 255, colour[1] / 255, 0, 1)
        second = floats(0, 0, colour[2] / 255, 0)
        how = k % 4
        if how == 0:
            buf = gles.new_buffer(UNIFORM_BUFFER, BLOCK, first + bytes(48) + second)
        elif how == 1:  # storage first, then two partial uploads
            buf = gles.new_buffer(UNIFORM_BUFFER, BLOCK)
            gl.glBufferSubData(UNIFORM_BUFFER, 0, 16, first)
            gl.glBufferSubData(UNIFORM_BUFFER, 64, 16, second)
        elif how == 2:  # storage first, then a mapped write of the whole range
            buf = gles.new_buffer(UNIFORM_BUFFER, BLOCK)
            gles.map_write(UNIFORM_BUFFER, 0, first + bytes(48) + second, gles.MAP_WRITE | 0x4)  # INVALIDATE_RANGE
        else:  # filled with zeros, then partly rewritten
            buf = gles.new_buffer(UNIFORM_BUFFER, BLOCK, bytes(BLOCK))
            gl.glBufferSubData(UNIFORM_BUFFER, 0, 16, first)
            gles.map_write(UNIFORM_BUFFER, 64, second)
        return buf, colour

    thread = threading.Thread(target=first_shader, daemon=True)  # a stuck worker must not keep the process
    started = time.monotonic()
    thread.start()
    made, before, during, after, k = [], 0, 0, 0, 0
    while after < EXTRA and k < MAX_BUFFERS and time.monotonic() - started < TIME_LIMIT:
        was_linking = linking.is_set()
        made.append(fill(k))
        if linked.is_set() or finished.is_set():
            after += 1
        elif was_linking:  # created wholly between the start of the link call and its return
            during += 1
        else:
            before += 1
        if k % 3 == 0:
            gles.draw(plain)
        if k % 5 == 4:
            gl.glDeleteBuffers(1, C.byref(made.pop(len(made) // 2)[0]))
        k += 1
    thread.join(TIME_LIMIT)
    gl.glFinish()

    summary = 'delay_ms %.1f buffers before %d during %d after %d' % (delay_ms, before, during, after)
    if thread.is_alive() or 'problem' in worker:
        print('RESULT FAIL shader thread:', worker.get('problem', 'did not finish'), summary, flush=True)
        sys.stdout.flush()
        os._exit(1)  # the worker may be stuck inside the driver
    if not before or not during or after < EXTRA:
        print('RESULT FAIL no overlap', summary, flush=True)
        return 1

    def wrong(colour):
        gl.glDrawArrays(4, 0, 3)
        return any(abs(a - b) > 1 for a, b in zip(gles.pixel(), colour))

    gl.glUseProgram(worker['program'])
    bad = 0
    for buf, colour in made:
        gl.glBindBufferBase(UNIFORM_BUFFER, 0, buf)
        bad += wrong(colour)
    for buf, colour in made[:64]:  # updated in part, rewritten whole, updated in part again
        gl.glBindBuffer(UNIFORM_BUFFER, buf)
        gl.glBufferSubData(UNIFORM_BUFFER, 0, 16, floats(1, colour[1] / 255, 0, 1))
        gl.glBindBufferBase(UNIFORM_BUFFER, 0, buf)
        bad += wrong((255, colour[1], colour[2], 255))
        gl.glBufferSubData(UNIFORM_BUFFER, 0, BLOCK, floats(0, 1, 0, 1) + bytes(48) + floats(0, 0, 1, 0))
        bad += wrong((0, 255, 255, 255))
        gl.glBufferSubData(UNIFORM_BUFFER, 64, 16, floats(1, 0, 0, 0))
        bad += wrong((255, 255, 0, 255))
    error = gl.glGetError()
    words = gles.pushed_words()
    gles.report_renderer()
    if not gles.on_panfrost():
        print('SKIP pushing variants were built: not Panfrost', flush=True)
        pushing = 'not checked'
        log_ok = True
    else:
        pushing = 'word counts %s' % words
        log_ok = any(n > 0 for n in words) if gles.push_enabled() else not words
    ok = not bad and not error and not worker['error'] and log_ok
    print(
        'RESULT',
        'PASS' if ok else 'FAIL',
        'wrong',
        bad,
        'errors',
        hex(error),
        hex(worker['error']),
        'pushing',
        pushing,
        summary,
        flush=True
    )
    return 0 if ok else 1


if __name__ == '__main__':
    if len(sys.argv) == 3 and sys.argv[1] == '--round':
        sys.exit(run_round(float(sys.argv[2])))
    sys.exit(run_rounds(int(sys.argv[1]) if len(sys.argv) > 1 else 20))
