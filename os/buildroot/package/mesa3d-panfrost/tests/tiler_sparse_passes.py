#!/usr/bin/env python3
"""A render pass whose draws add up to fewer than seven vertices, instances included, keeps the coarse tiler
levels; any other pass gets the spread ones. Checks the pictures of passes on either side of that limit at
several framebuffer sizes, and the hierarchy mask of each pass, read from the driver's descriptor trace
(PAN_MESA_DEBUG=trace, which this program adds to its environment). Then runs itself again with
PAN_TILER_HIERARCHY_MASK set, which every pass must follow.

usage: python3 tiler_sparse_passes.py"""
import ctypes as C
import os
import re
import subprocess
import sys

OVERRIDE = 'PAN_TILER_HIERARCHY_MASK'
# The trace goes to the driver's standard error, which is not buffered and which gles sends to a file
os.environ['PAN_MESA_DEBUG'] = ','.join(filter(None, (os.environ.get('PAN_MESA_DEBUG'), 'trace')))
os.environ['PANDECODE_DUMP_FILE'] = 'stderr'

import gles  # noqa: E402  the driver reads the two variables when it loads
from gles import BLUE, GREEN, RED, gl, rgba  # noqa: E402

SIZES = ((16, 16), (480, 272), (960, 544), (1280, 960), (2100, 40), (4096, 16))
SPREAD = {2: 0x82, 3: 0xa2, 4: 0xaa, 5: 0xea, 6: 0xee, 7: 0xfe}  # the driver's table, by number of levels
STEP, LEG = 8, 6  # the grid of small triangles: one per STEP pixels, LEG pixels along each axis
YELLOW = (1, 1, 0, 1)

FS = """#version 300 es
precision mediump float;
uniform vec4 c;
out vec4 o;
void main() { o = c; }"""
# Two triangles covering the viewport, as a strip of four vertices or a list of six
VS_STRIP = """#version 300 es
void main() {
    vec2 p = vec2(float(gl_VertexID & 1), float((gl_VertexID >> 1) & 1));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}"""
VS_LIST = """#version 300 es
void main() {
    int v = gl_VertexID < 3 ? gl_VertexID : 6 - gl_VertexID;
    vec2 p = vec2(float(v & 1), float((v >> 1) & 1));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}"""
# Triangle t sits in cell (t % cols, t / cols); g = (cell width, cell height, cols, leg / step)
VS_GRID = """#version 300 es
uniform vec4 g;
void main() {
    int t = gl_VertexID / 3, k = gl_VertexID % 3, cols = int(g.z);
    vec2 cell = vec2(float(t % cols), float(t / cols));
    vec2 d = vec2(float(k & 1), float(k >> 1)) * g.w;
    gl_Position = vec4((cell + d) * g.xy - 1.0, 0.0, 1.0);
}"""

gl.glClearColor.argtypes = [C.c_float] * 4
dpy, cfg = gles.open_display()
gles.make_current(dpy, gles.create_context(dpy, cfg))
gles.report_renderer()
report = gles.Report()
full = gles.link_program(gles.VS_FULL, FS)
strip = gles.link_program(VS_STRIP, FS)
six = gles.link_program(VS_LIST, FS)
grid = gles.link_program(VS_GRID, FS)


def colour(prog, value):
    gl.glUseProgram(prog)
    gl.glUniform4f(gl.glGetUniformLocation(prog, b'c'), *value)


def clear(value):
    gl.glClearColor(*value)
    gl.glClear(0x4000)


def whole(name, width, height, want):
    """Every pixel of the target must have one colour."""
    got = (C.c_ubyte * (width * height * 4))()
    gl.glReadPixels(0, 0, width, height, 0x1908, 0x1401, got)
    wrong = bytes(got) != bytes(rgba(want)) * (width * height)
    first = next((i // 4 for i in range(0, len(got), 4) if tuple(got[i:i + 4]) != rgba(want)), 0) if wrong else 0
    detail = 'first wrong pixel %d,%d' % (first % width, first // width) if wrong else ''
    report.record('%dx%d %s' % (width, height, name), not wrong, detail)


class Trace:
    """The hierarchy masks of the passes submitted since the last call, from the descriptor trace."""
    def __init__(self):
        self.seen = 0
        self.levels = None  # how many levels the GPU has: the bits of the first mask seen
        self.checked = 0  # passes whose mask was compared

    def masks(self):
        gl.glFinish()
        end = os.fstat(2).st_size
        new, self.seen = os.pread(2, end - self.seen, self.seen), end
        return {int(value) for value in re.findall(rb'Hierarchy Mask: (\d+)', new)}

    def want(self, width, height, sparse):
        """What the driver selects: a base mask, moved up until its top level covers the framebuffer."""
        base = int(os.environ.get(OVERRIDE, '0'), 0)
        if not base:
            base = (1 << self.levels) - 1 if sparse else SPREAD[self.levels]
        bins = -(-max(width, height) // 16)
        return base << max(0, bins.bit_length() - base.bit_length())

    def check(self, name, width, height, sparse):
        got = self.masks()
        if not gles.on_panfrost() or not got:
            report.skip(name + ': tiler levels', 'no descriptor trace from this driver')
            return
        if self.levels is None:
            self.levels = bin(next(iter(got))).count('1')
        if self.levels not in SPREAD:
            report.skip(name + ': tiler levels', 'the GPU has %d levels, which are not spread' % self.levels)
            return
        want = self.want(width, height, sparse)
        self.checked += 1
        report.record(name + ': tiler levels', got == {want},
                      'masks %s want %#x' % (', '.join('%#x' % mask for mask in sorted(got)), want))


trace = Trace()


def passes(width, height):
    tex = C.c_uint()
    gl.glGenTextures(1, C.byref(tex))
    gl.glBindTexture(0x0DE1, tex)
    gl.glTexStorage2D(0x0DE1, 1, 0x8058, width, height)
    gles.bind_target(tex)
    target = gles.integer(0x8CA6)  # the framebuffer bind_target() made
    gl.glViewport(0, 0, width, height)

    def check(name, want, sparse):
        trace.check('%dx%d %s' % (width, height, name), width, height, sparse)
        whole(name, width, height, want)
        trace.masks()  # reading back may submit passes of its own

    trace.masks()

    clear(RED)
    colour(full, GREEN)
    gl.glDrawArrays(4, 0, 3)
    check('one triangle', GREEN, True)

    clear(RED)
    colour(strip, BLUE)
    gl.glDrawArrays(5, 0, 4)
    check('two triangles as a strip', BLUE, True)

    clear(RED)
    colour(six, GREEN)
    gl.glDrawArrays(4, 0, 6)
    check('six vertices in one draw', GREEN, True)

    clear(RED)
    colour(six, BLUE)
    gl.glDrawArrays(4, 0, 7)
    check('seven vertices in one draw', BLUE, False)

    # Draws of three vertices add up over one pass: two stay under the limit, three pass it
    for count, want in ((2, BLUE), (3, YELLOW)):
        clear(RED)
        colour(full, want)
        for i in range(count):
            left, right = width * i // count, width * (i + 1) // count
            gl.glViewport(left, 0, right - left, height)
            gl.glDrawArrays(4, 0, 3)
        gl.glViewport(0, 0, width, height)
        check('%d draws of one triangle in one pass' % count, want, count == 2)

    # Instances count: two of three vertices stay under the limit, three pass it
    for count, want in ((2, GREEN), (3, YELLOW)):
        clear(RED)
        colour(full, want)
        gl.glDrawArraysInstanced(4, 0, 3, count)
        check('one triangle, %d instances' % count, want, count == 2)

    # One covering triangle and then many small ones in the same pass
    cols, rows = width // STEP, height // STEP
    clear(RED)
    colour(full, BLUE)
    gl.glDrawArrays(4, 0, 3)
    colour(grid, GREEN)
    gl.glUniform4f(gl.glGetUniformLocation(grid, b'g'), 2.0 * STEP / width, 2.0 * STEP / height, cols, LEG / STEP)
    gl.glDrawArrays(4, 0, cols * rows * 3)
    name = '%dx%d one triangle, then %d small ones' % (width, height, cols * rows)
    trace.check(name, width, height, False)
    cells = {(0, 0), (cols - 1, 0), (0, rows - 1), (cols - 1, rows - 1), (cols // 2, rows // 2)}
    inside = all(gles.pixel(x * STEP + 1, y * STEP + 1) == rgba(GREEN) for x, y in cells)
    between = all(gles.pixel(x * STEP + STEP - 1, y * STEP + STEP - 1) == rgba(BLUE) for x, y in cells)
    report.record(name, inside and between)
    trace.masks()

    # The pass after a dense one is sparse again
    clear(RED)
    colour(strip, YELLOW)
    gl.glDrawArrays(5, 0, 4)
    check('two triangles after a dense pass', YELLOW, True)

    # One triangle into four samples, resolved by a blit, which is a pass of its own
    samples = min(4, gles.integer(0x8D57))
    msaa, store = C.c_uint(), C.c_uint()
    gl.glGenRenderbuffers(1, C.byref(store))
    gl.glBindRenderbuffer(0x8D41, store)
    gl.glRenderbufferStorageMultisample(0x8D41, samples, 0x8058, width, height)
    gl.glGenFramebuffers(1, C.byref(msaa))
    gl.glBindFramebuffer(0x8D40, msaa)
    gl.glFramebufferRenderbuffer(0x8D40, 0x8CE0, 0x8D41, store)
    if gl.glCheckFramebufferStatus(0x8D40) != 0x8CD5:
        report.skip('%dx%d multisampled pass' % (width, height), 'framebuffer incomplete')
    else:
        clear(RED)
        colour(full, GREEN)
        gl.glDrawArrays(4, 0, 3)
        gl.glBindFramebuffer(0x8CA9, target)
        gl.glBlitFramebuffer(0, 0, width, height, 0, 0, width, height, 0x4000, 0x2600)
        gl.glBindFramebuffer(0x8D40, target)
        check('one triangle with %d samples, resolved' % samples, GREEN, True)
    gl.glBindFramebuffer(0x8D40, target)
    gl.glDeleteFramebuffers(1, C.byref(msaa))
    gl.glDeleteRenderbuffers(1, C.byref(store))
    report.gl_error('%dx%d' % (width, height))


def forced(mask):
    """A run with the levels forced must compare the mask of as many passes as this one did, with every check
    passing. Each check it skipped is reported as skipped here, once."""
    name = '%s=%s' % (OVERRIDE, mask)
    done = subprocess.run([sys.executable, os.path.abspath(__file__)], env=dict(os.environ, **{OVERRIDE: mask}),
                          capture_output=True, text=True)
    lines = done.stdout.splitlines()
    failed = [line for line in lines if line.startswith('FAIL')]
    skipped = [line for line in lines if line.startswith('SKIP')]
    print('\n'.join('    ' + line for line in failed), end='\n' if failed else '', flush=True)
    for line in skipped:
        report.skip(name, line[5:])
    if skipped and not failed and not done.returncode:
        return
    checked = sum(line.startswith('OK') and ': tiler levels masks ' in line for line in lines)
    ok = not done.returncode and not failed and not skipped and trace.checked > 0 and checked == trace.checked
    report.record(name + ': every pass follows it', ok, '%d of %d passes compared' % (checked, trace.checked))


for size in SIZES:
    passes(*size)
if OVERRIDE not in os.environ:
    for mask in ('0x03', '0x82'):
        forced(mask)
report.finish()
