"""EGL surfaceless and GLES 3 helpers shared by the driver tests in this folder."""
import ctypes as C
import os
import re
import struct
import sys
import tempfile

# Ask the driver to log what it optimises; must be set before the libraries load. Its log goes to a
# file that driver_log() reads; Python's own messages still reach the terminal.
os.environ['PAN_MESA_DEBUG'] = ','.join(filter(None, [os.environ.get('PAN_MESA_DEBUG'), 'perf']))
_driver_log = tempfile.TemporaryFile()
sys.stderr.flush()
sys.stderr = os.fdopen(os.dup(2), 'w')
os.dup2(_driver_log.fileno(), 2)

egl = C.CDLL('libEGL.so.1')
gl = C.CDLL('libGLESv2.so.2')
egl.eglGetPlatformDisplay.restype = C.c_void_p
egl.eglGetPlatformDisplay.argtypes = [C.c_uint, C.c_void_p, C.c_void_p]
egl.eglCreateContext.restype = C.c_void_p
egl.eglCreateContext.argtypes = [C.c_void_p, C.c_void_p, C.c_void_p, C.c_void_p]
egl.eglInitialize.argtypes = [C.c_void_p, C.c_void_p, C.c_void_p]
egl.eglChooseConfig.argtypes = [C.c_void_p, C.c_void_p, C.c_void_p, C.c_int, C.c_void_p]
egl.eglMakeCurrent.argtypes = [C.c_void_p] * 4
egl.eglGetProcAddress.restype = C.c_void_p
egl.eglGetProcAddress.argtypes = [C.c_char_p]
gl.glMapBufferRange.restype = C.c_void_p
gl.glMapBufferRange.argtypes = [C.c_uint, C.c_ssize_t, C.c_ssize_t, C.c_uint]
gl.glBufferData.argtypes = [C.c_uint, C.c_ssize_t, C.c_void_p, C.c_uint]
gl.glBufferSubData.argtypes = [C.c_uint, C.c_ssize_t, C.c_ssize_t, C.c_void_p]
gl.glBindBufferRange.argtypes = [C.c_uint, C.c_uint, C.c_uint, C.c_ssize_t, C.c_ssize_t]
gl.glCopyBufferSubData.argtypes = [C.c_uint, C.c_uint, C.c_ssize_t, C.c_ssize_t, C.c_ssize_t]
gl.glGetString.restype = C.c_char_p
gl.glUniform1f.argtypes = [C.c_int, C.c_float]
gl.glUniform4f.argtypes = [C.c_int] + [C.c_float] * 4

UNIFORM_BUFFER, FEEDBACK_BUFFER, COPY_READ_BUFFER = 0x8A11, 0x8C8E, 0x8F36
DYNAMIC_DRAW = 0x88E8
MAP_WRITE, MAP_INVALIDATE_BUFFER, MAP_UNSYNCHRONIZED, MAP_PERSISTENT = 0x2, 0x8, 0x20, 0x40
RED, GREEN, BLUE = (1, 0, 0, 1), (0, 1, 0, 1), (0, 0, 1, 1)
SIZE = 16
CONTEXT_ES3 = (C.c_int * 3)(0x3098, 3, 0x3038)

# One triangle covering the viewport, without vertex buffers
VS_FULL = """#version 300 es
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}"""
# Writes a constant through transform feedback
VS_CAPTURE = """#version 300 es
out vec4 cap;
void main() {
    cap = vec4(1.0, 0.0, 1.0, 1.0);
    gl_Position = vec4(0.0, 0.0, 0.0, 1.0);
    gl_PointSize = 1.0;
}"""
FS_BLACK = """#version 300 es
precision highp float;
out vec4 o;
void main() { o = vec4(0.0); }"""


def fail(message):
    raise SystemExit('ERROR ' + message)


def open_display():
    """Initialise EGL without a window system; return the display and a config."""
    dpy = egl.eglGetPlatformDisplay(0x31DD, None, None)  # EGL_PLATFORM_SURFACELESS_MESA
    if not dpy or not egl.eglInitialize(dpy, None, None):
        fail('no surfaceless EGL display')
    attrs = (C.c_int * 5)(0x3040, 0x40, 0x3033, 0x0001, 0x3038)  # RENDERABLE_TYPE ES3, SURFACE_TYPE PBUFFER
    cfg, count = C.c_void_p(), C.c_int()
    if not egl.eglChooseConfig(dpy, attrs, C.byref(cfg), 1, C.byref(count)) or not count.value:
        fail('no EGL config')
    if not egl.eglBindAPI(0x30A0):
        fail('eglBindAPI')
    return dpy, cfg


def create_context(dpy, cfg, share=None):
    ctx = egl.eglCreateContext(dpy, cfg, share, CONTEXT_ES3)
    if not ctx:
        fail('eglCreateContext')
    return ctx


def make_current(dpy, ctx):
    if not egl.eglMakeCurrent(dpy, None, None, ctx):
        fail('eglMakeCurrent')


def renderer():
    return gl.glGetString(0x1F01).decode()


def report_renderer():
    """Tell the runner which driver ran, and whether its driver-log checks apply to it."""
    print('RENDERER', renderer(), flush=True)
    print('DRIVER', 'Bifrost Panfrost' if on_panfrost() else 'other', flush=True)


def integer(name, program=None):
    """One integer of context state, or of a program."""
    value = C.c_int()
    if program is None:
        gl.glGetIntegerv(name, C.byref(value))
    else:
        gl.glGetProgramiv(program, name, C.byref(value))
    return value.value


def version():
    """GLES version of the current context as (major, minor)."""
    return integer(0x821B), integer(0x821C)


def has_extension(name):
    return name in gl.glGetString(0x1F03).decode().split()


def extension_function(name, result, *arguments):
    """Extension entry points are not exported by the library; ask EGL for them."""
    address = egl.eglGetProcAddress(name.encode())
    if not address:
        fail('no ' + name)
    return C.CFUNCTYPE(result, *arguments)(address)


def _log(getter, obj):
    text = C.create_string_buffer(4096)
    getter(obj, 4096, None, text)
    return text.value.decode()


def compile_shader(kind, source):
    shader = gl.glCreateShader(kind)
    text = source.encode()
    gl.glShaderSource(shader, 1, C.byref(C.c_char_p(text)), None)
    gl.glCompileShader(shader)
    ok = C.c_int()
    gl.glGetShaderiv(shader, 0x8B81, C.byref(ok))
    if not ok.value:
        fail('shader compile: ' + _log(gl.glGetShaderInfoLog, shader))
    return shader


def link_program(vertex, fragment, feedback=None, bindings=(), around_link=None):
    """Link a program; bindings maps uniform block names to binding points. around_link is a pair of
    functions called immediately before and after glLinkProgram."""
    prog = gl.glCreateProgram()
    gl.glAttachShader(prog, compile_shader(0x8B31, vertex))
    gl.glAttachShader(prog, compile_shader(0x8B30, fragment))
    if feedback:
        gl.glTransformFeedbackVaryings(prog, 1, (C.c_char_p * 1)(feedback.encode()), 0x8C8D)
    if around_link:
        around_link[0]()
    gl.glLinkProgram(prog)
    if around_link:
        around_link[1]()
    ok = C.c_int()
    gl.glGetProgramiv(prog, 0x8B82, C.byref(ok))
    if not ok.value:
        fail('program link: ' + _log(gl.glGetProgramInfoLog, prog))
    for name, point in bindings:
        index = gl.glGetUniformBlockIndex(prog, name.encode())
        if index == 0xFFFFFFFF:
            fail('no uniform block ' + name)
        gl.glUniformBlockBinding(prog, index, point)
    return prog


def new_texture():
    tex = C.c_uint()
    gl.glGenTextures(1, C.byref(tex))
    gl.glBindTexture(0x0DE1, tex)
    gl.glTexStorage2D(0x0DE1, 1, 0x8058, SIZE, SIZE)
    return tex


def bind_target(tex):
    """Framebuffer and vertex array objects belong to one context; create them for the current one."""
    fbo, vao = C.c_uint(), C.c_uint()
    gl.glGenFramebuffers(1, C.byref(fbo))
    gl.glBindFramebuffer(0x8D40, fbo)
    gl.glFramebufferTexture2D(0x8D40, 0x8CE0, 0x0DE1, tex, 0)
    if gl.glCheckFramebufferStatus(0x8D40) != 0x8CD5:
        fail('framebuffer incomplete')
    gl.glGenVertexArrays(1, C.byref(vao))
    gl.glBindVertexArray(vao)


def new_buffer(target, size, data=None, usage=DYNAMIC_DRAW):
    buf = C.c_uint()
    gl.glGenBuffers(1, C.byref(buf))
    gl.glBindBuffer(target, buf)
    gl.glBufferData(target, size, data, usage)
    return buf


def map_write(target, offset, data, access=MAP_WRITE, length=None):
    """Map a range for writing, copy data to its start and unmap."""
    ptr = gl.glMapBufferRange(target, offset, len(data) if length is None else length, access)
    if not ptr:
        fail('glMapBufferRange failed, error 0x%x' % gl.glGetError())
    C.memmove(ptr, data, len(data))
    if not gl.glUnmapBuffer(target):
        fail('glUnmapBuffer reported lost contents')


def draw(prog, x=0, width=SIZE):
    gl.glViewport(x, 0, width, SIZE)
    gl.glUseProgram(prog)
    gl.glDrawArrays(4, 0, 3)


def capture(prog, buf):
    """Have the GPU write magenta into the first 16 bytes of buf."""
    gl.glBindBufferBase(FEEDBACK_BUFFER, 0, buf)
    gl.glUseProgram(prog)
    gl.glEnable(0x8C89)  # RASTERIZER_DISCARD
    gl.glBeginTransformFeedback(0)
    gl.glDrawArrays(0, 0, 1)
    gl.glEndTransformFeedback()
    gl.glDisable(0x8C89)
    gl.glBindBufferBase(FEEDBACK_BUFFER, 0, 0)


def pixel(x=1, y=1):
    out = (C.c_ubyte * 4)()
    gl.glReadPixels(x, y, 1, 1, 0x1908, 0x1401, out)
    return tuple(out)


def driver_log():
    os.lseek(_driver_log.fileno(), 0, os.SEEK_SET)
    return os.read(_driver_log.fileno(), 1 << 22).decode(errors='replace')


def is_bifrost_panfrost(name):
    """True for a renderer string of the Panfrost driver on one of the Bifrost GPUs, such as
    'Mali-G52 r1 (Panfrost)'."""
    return re.match(r'Mali-G(31|51|52|71|72|76)\b.*\(Panfrost\)', name) is not None


def on_panfrost():
    return is_bifrost_panfrost(renderer())


def push_enabled():
    return 'noubopush' not in os.environ['PAN_MESA_DEBUG']


def pushed_words():
    """Word counts of the pushing shader variants the driver has built so far."""
    return [int(n) for n in re.findall(r'Pushing (\d+) words from application UBOs', driver_log())]


def push_switches():
    """Every change between pushing and ordinary variants the driver has made at a draw, in order."""
    return re.findall(r'Application UBO push (on|off)', driver_log())


def rgba(colour):
    return tuple(int(round(v * 255)) for v in colour)


def floats(*values):
    return struct.pack('%df' % len(values), *values)


class Report:
    """Counts checks and prints one line each."""
    def __init__(self):
        self.results = []
        self.skipped = 0

    def check(self, name, got, want):
        ok = all(abs(a - b) <= 1 for a, b in zip(got, want))
        self.record(name, ok, '%s want %s' % (got, want))

    def record(self, name, ok, detail=''):
        self.results.append(bool(ok))
        print('OK  ' if ok else 'FAIL', name, detail, flush=True)

    def gl_error(self, where):
        error = gl.glGetError()
        if error:
            self.record('GL error at ' + where, False, hex(error))

    def skip(self, name, why):
        self.skipped += 1
        print('SKIP', name + ':', why, flush=True)

    def check_pushed(self):
        """On Panfrost, the driver must have built variants that push at least one word, or none at all when
        pushing is switched off."""
        if not on_panfrost():
            self.skip('pushing variants were built', 'not Panfrost')
            return
        words = pushed_words()
        ok = any(n > 0 for n in words) if push_enabled() else not words
        self.record('pushing variants built', ok, 'word counts %s, pushing enabled %s' % (words, push_enabled()))

    def check_switch(self, name, action, want, may_reject=False):
        """The draw in action must make the driver go to the pushing variant (want 'on') or leave it ('off'),
        as its log shows. With pushing switched off there must be no change. may_reject marks a draw that
        GL is allowed to refuse; a refused draw never reaches the driver and proves nothing. A GL error on
        any other draw is a failure."""
        if not on_panfrost():
            action()
            self.skip(name, 'not Panfrost')
            return
        before = len(push_switches())
        gl.glGetError()
        action()
        error = gl.glGetError()
        got = push_switches()[before:]
        if error and may_reject and not got:
            self.skip(name, 'draw rejected by GL, error 0x%x' % error)
            return
        if error:
            self.record(name, False, 'GL error 0x%x' % error)
            return
        expect = [want] if push_enabled() else []
        self.record(name, got == expect, 'driver log %s want %s' % (got, expect))

    def finish(self):
        gl.glFinish()
        ok = all(self.results)
        line = 'RESULT %s %d of %d' % ('PASS' if ok else 'FAIL', sum(self.results), len(self.results))
        print(line + (', %d skipped' % self.skipped if self.skipped else ''), flush=True)
        sys.exit(0 if ok else 1)
