#!/usr/bin/env python3
"""Prints the C of a GLES library that draws nothing, with every gl name found on stdin (nm -D of the core, strings).

It counts the calls and, after gl_watch(1), sums up all that would make the picture: draws with their vertices, what
goes into uniforms and the texels under each quad: where a core keeps a picture in its atlas doesn't matter. Two cores
that draw the same have the same sum."""
import re
import sys

REAL = r"""
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static long made;
unsigned long gl_calls, gl_errors, gl_sent, gl_draws;
static unsigned long sum = 1469598103934665603ul;
static int watching;
void gl_watch(int on) { watching = on; }
unsigned long gl_sum(void) { return sum; }
static void note(const void *p, size_t n) {
    const unsigned char *b = p;
    if (!watching || !p) return;
    for (; n >= 8; n -= 8, b += 8) { uint64_t v; memcpy(&v, b, 8); sum = (sum ^ v) * 1099511628211ul; sum ^= sum >> 29; }
    while (n--) sum = (sum ^ *b++) * 1099511628211ul;
}
static void word(unsigned long v) { note(&v, sizeof v); }
static struct { char *p; size_t n; } buffers[4096];
static struct { unsigned target, id; } bound[16];
static unsigned *slot(unsigned target) {
    int i = 0;
    while (i < 15 && bound[i].target && bound[i].target != target) i++;
    bound[i].target = target;
    return &bound[i].id;
}
void glBindBuffer(unsigned t, unsigned id) { gl_calls++; *slot(t) = id; }
void glBufferData(unsigned t, long n, const void *p, unsigned u) {
    gl_calls++;
    unsigned id = *slot(t) & 4095;
    if (buffers[id].n < (size_t)n) { free(buffers[id].p); buffers[id].p = calloc(1, n); buffers[id].n = n; }
    if (p) { memcpy(buffers[id].p, p, n); gl_sent += n; if (t != 0x8A11) note(p, n); }
}
void glBufferSubData(unsigned t, long at, long n, const void *p) {
    gl_calls++;
    unsigned id = *slot(t) & 4095;
    gl_sent += n;
    if (buffers[id].p && at + n <= (long)buffers[id].n) memcpy(buffers[id].p + at, p, n);
    if (t != 0x8A11) note(p, n);
}
void *glMapBufferRange(unsigned t, long at, long n, unsigned f) { gl_calls++; return buffers[*slot(t) & 4095].p + at; }
unsigned char glUnmapBuffer(unsigned t) { gl_calls++; return 1; }
static struct { uint32_t *p; int w, h; } textures[65536];
static unsigned unit, units[32];
void glActiveTexture(unsigned u) { gl_calls++; unit = (u - 0x84C0) & 31; }
void glBindTexture(unsigned t, unsigned id) { gl_calls++; units[unit] = id & 65535; }
void glTexSubImage2D(unsigned t, int l, int x, int y, int w, int h, unsigned f, unsigned ty, const void *p) {
    gl_calls++;
    unsigned id = *slot(0x88EC), to = units[unit];
    gl_sent += (long)w * h * 4;
    if (watching == 2) fprintf(stderr, "upload to %u (%dx%d): %d,%d %dx%d\n", to, textures[to].w, textures[to].h, x, y, w, h);
    if (id) p = buffers[id & 4095].p + (size_t)p;
    if (!p || !textures[to].p) return;
    for (int i = 0; i < h && y + i < textures[to].h; i++)
        if (x + w <= textures[to].w) memcpy(textures[to].p + (size_t)(y + i) * textures[to].w + x, (const uint32_t *)p + (size_t)i * w, w * 4ul);
    if (textures[to].h < 512) { word(x | (unsigned long)y << 32); note(p, (size_t)w * h * 4); } /* colours, lines */
}
void glTexImage2D(unsigned t, int l, int i, int w, int h, int b, unsigned f, unsigned ty, const void *p) {
    gl_calls++;
    unsigned to = units[unit];
    free(textures[to].p);
    textures[to].p = calloc((size_t)w * h, 4); textures[to].w = w; textures[to].h = h;
}
/* what the next draw goes by; it counts only if that draw shows something */
static struct { float v[16]; } uniforms[256][64];
static struct { int on[64]; unsigned what[64]; } switches;
static struct { unsigned program, blend[4]; int scissor[4], viewport[4]; unsigned blocks[16]; } state;
static char names[64][48];
int glGetUniformLocation(unsigned p, const char *name) {
    int i = 1;
    while (i < 63 && names[i][0] && strncmp(names[i], name, 47)) i++;
    strncpy(names[i], name, 47);
    return i;
}
static void set(int l, const void *v, size_t n) { if (l >= 0) memcpy(uniforms[state.program & 255][l & 63].v, v, n > 64 ? 64 : n); }
void glUseProgram(unsigned p) { gl_calls++; state.program = p; }
void glUniform1i(int l, int v) { gl_calls++; set(l, &v, 4); }
void glUniform1f(int l, float v) { gl_calls++; set(l, &v, 4); }
void glUniform4f(int l, float a, float b, float c, float d) { gl_calls++; float v[4] = {a, b, c, d}; set(l, v, 16); }
void glUniform4fv(int l, int n, const float *v) { gl_calls++; set(l, v, n * 16); }
void glUniformMatrix4fv(int l, int n, unsigned char t, const float *v) { gl_calls++; set(l, v, n * 64); }
void glBlendFunc(unsigned a, unsigned b) { gl_calls++; state.blend[0] = state.blend[2] = a; state.blend[1] = state.blend[3] = b; }
void glBlendFuncSeparate(unsigned a, unsigned b, unsigned c, unsigned d) { gl_calls++; state.blend[0] = a; state.blend[1] = b; state.blend[2] = c; state.blend[3] = d; }
static void turn(unsigned a, int on) { int i = 0; while (i < 63 && switches.what[i] && switches.what[i] != a) i++; switches.what[i] = a; switches.on[i] = on; }
void glEnable(unsigned a) { gl_calls++; turn(a, 1); }
void glDisable(unsigned a) { gl_calls++; turn(a, 0); }
void glScissor(int x, int y, int w, int h) { gl_calls++; int v[4] = {x, y, w, h}; memcpy(state.scissor, v, 16); }
void glViewport(int x, int y, int w, int h) { gl_calls++; int v[4] = {x, y, w, h}; memcpy(state.viewport, v, 16); }
void glBindBufferBase(unsigned t, unsigned i, unsigned id) { gl_calls++; *slot(t) = id; if (t == 0x8A11) state.blocks[i & 15] = id; }
static int before_draw;
static void found(void) {
    if (!before_draw) return;
    before_draw = 0;
    note(&state, sizeof state);
    note(&switches, sizeof switches);
    note(uniforms[state.program & 255], sizeof uniforms[0]);
    for (int i = 0; i < 16; i++) if (state.blocks[i]) note(buffers[state.blocks[i] & 4095].p, buffers[state.blocks[i] & 4095].n);
}

/* six corners with s, t, r, q: the texels between them, and which way they go; nothing if all are see-through, as the
 * shaders draw nothing then */
static void texels(const char *p, int stride, const char *corners, int step) {
    float s[6], v[6], s0 = 1e9f, s1 = -1e9f, t0 = 1e9f, t1 = -1e9f;
    int perspective = 1; /* the VDP1's have 0 and at most 1 in the other two, a VDP2 layer something else, or only 0 */
    for (int i = 0; i < 6; i++) { const float *c = (const float *)(p + i * stride); if (c[2] != 0 || c[3] > 1) perspective = 0; }
    for (int i = 0; i < 6; i++) {
        const float *c = (const float *)(p + i * stride);
        if (perspective && c[3] == 0 && c[0] == 0) { s[i] = v[i] = -1; continue; } /* counts for nothing between the others */
        float q = perspective && c[3] ? c[3] : 1;
        s[i] = c[0] / q; v[i] = c[1] / q;
        if (s[i] < s0) s0 = s[i];
        if (s[i] > s1) s1 = s[i];
        if (v[i] < t0) t0 = v[i];
        if (v[i] > t1) t1 = v[i];
    }
    /* the inside corners of a sprite in pieces are just at a texel's edge: a hair to either side, as the row in the
     * atlas rounds it, is the same */
    s0 += 0.02f; t0 += 0.02f; s1 -= 0.02f; t1 -= 0.02f;
    const unsigned id = units[0];
    int seen = !textures[id].p;
    for (int y = (int)t0; !seen && y < t1 && y >= 0 && y < textures[id].h; y++)
        for (int x = (int)s0; !seen && x < s1 && x >= 0 && x < textures[id].w; x++) seen = textures[id].p[(size_t)y * textures[id].w + x] != 0;
    if (!seen) return;
    found();
    /* a VDP2 layer has in the other two where its line colours are, or a height */
    const float *first = (const float *)p, *third = (const float *)(p + 2 * stride);
    const int line = !perspective && first[2] - (int)first[2] > 0.01f && textures[id].p;
    for (int x = (int)first[2]; line && x < third[2] && x < textures[id].w && first[3] < textures[id].h; x++) note(textures[id].p + (size_t)(int)first[3] * textures[id].w + x, 4);
    for (int i = 0; i < 6; i++) { if (!line) note(p + i * stride + 8, 8); if (corners) note(corners + i * step, 8); }
    for (int i = 0; i < 6; i++) if (s[i] >= 0) { int c[2] = {(int)((s[i] - (int)s0) * 16 + 1.27f), (int)((v[i] - (int)t0) * 16 + 1.27f)}; note(c, 8); }
    if (watching == 3) {
        unsigned long had = 0;
        for (int y = (int)t0; textures[id].p && y < t1 && y < textures[id].h; y++) for (int x = (int)s0; x < s1 && x < textures[id].w; x++) had = had * 31 + textures[id].p[(size_t)y * textures[id].w + x];
        fprintf(stderr, "quad %ld program %u at", gl_draws, state.program);
        for (int i = 0; i < 6; i++) { const float *c = (const float *)(p + i * stride), *at = (const float *)(corners + i * step); fprintf(stderr, " %.2f,%.2f:%.3f,%.3f,%.4g,%.4g", corners ? at[0] : 0, corners ? at[1] : 0, s[i] - (int)s0, v[i] - (int)t0, line ? 0 : c[2], line ? 1 : c[3]); }
        fprintf(stderr, " texels %016lx\n", had);
    }
    if (!textures[id].p) return;
    for (int y = (int)t0; y < t1 && y >= 0 && y < textures[id].h; y++)
        for (int x = (int)s0; x < s1 && x >= 0 && x < textures[id].w; x++) note(textures[id].p + (size_t)y * textures[id].w + x, 4);
}
static struct { const char *p; int size, stride, on; } attributes[16];
void glVertexAttribPointer(unsigned i, int size, unsigned t, unsigned char norm, int stride, const void *p) {
    gl_calls++;
    attributes[i & 15].p = p; attributes[i & 15].size = size; attributes[i & 15].stride = stride ? stride : size * 4;
}
void glEnableVertexAttribArray(unsigned i) { gl_calls++; attributes[i & 15].on = 1; }
void glDisableVertexAttribArray(unsigned i) { gl_calls++; attributes[i & 15].on = 0; }
void glDrawArrays(unsigned mode, int first, int count) {
    gl_calls++; gl_draws++;
    const int tiles = attributes[1].on && attributes[1].size == 4 && count % 6 == 0;
    before_draw = watching;
    if (!tiles) { found(); word(mode | (unsigned long)count << 32); }
    unsigned id = *slot(0x8892);
    for (int i = 0; i < 16; i++) {
        if (!attributes[i].on) continue;
        const char *p = id ? buffers[id & 4095].p + (size_t)attributes[i].p : attributes[i].p;
        gl_sent += id ? 0 : count * attributes[i].size * 4;
        if (watching && p && i == 1 && tiles)
            for (int v = first; v < first + count; v += 6) texels(p + v * attributes[i].stride, attributes[i].stride, attributes[0].on && !id ? attributes[0].p + v * attributes[0].stride : NULL, attributes[0].stride);
        else if (watching && p && !(i == 0 && tiles)) for (int v = first; v < first + count; v++) note(p + v * attributes[i].stride, attributes[i].size * 4);
    }
}
unsigned glGetError(void) { gl_calls++; gl_errors++; return 0; }
"""
SPECIAL = {
    # position 0, texture 1, colours 2: one place each, or they overwrite each other
    "glGetAttribLocation": 'return strstr((char *)b, "osition") ? 0 : strcasestr((char *)b, "tex") ? 1 : 2;',
    "glCheckFramebufferStatus": "return 0x8CD5;",
    "glClientWaitSync": "return 0x911A;",
    "glGetString": 'return (long)"OpenGL ES 3.1 stub";',
    "glGetStringi": 'return (long)"GL_stub";',
}
print(REAL)
for name in sorted(set(re.findall(r"\bgl[A-Z]\w+", sys.stdin.read()))):
    if re.search(rf"\b{name}\(", REAL):
        continue
    body = SPECIAL.get(name)
    if body is None and re.match(r"glGen(?!erate)", name):
        body = "unsigned *o = (unsigned *)b; for (long i = 0; i < a; i++) o[i] = ++made; return 0;"
    elif body is None and re.match(r"glGet(Shader|Program)iv", name):
        body = "*(int *)c = b == 0x8B84 ? 0 : 1; return 0;"
    elif body is None and name == "glGetIntegerv":
        body = "*(int *)b = a == 0x0D33 ? 4096 : a == 0x821B ? 3 : a == 0x821C ? 1 : 0; return 0;"
    elif body is None and re.match(r"gl(Create|FenceSync)", name):
        body = "return ++made;"
    print(f"long {name}(long a, long b, long c, long d) {{ gl_calls++; {body or 'return 0;'} }}")
