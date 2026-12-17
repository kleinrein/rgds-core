// Regression test for both rotated screen textures. Uses surfaceless EGL only.
// From a built Tanuki tree, with this file copied to its root:
// clang-19 -O2 -std=gnu23 -no-pie -Isrc --embed-dir=src/video/hostshaders test_sharp.c build/release/glad/glad.c.o -lEGL -o test_sharp
// glFinish measures the filter in isolation, not application frame time.
#include <EGL/egl.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "glad/glad.h"
static const char vertex[] = {
#embed "main.vert"
    , 0};
// Original filter on ad604ab.
static const char ref[] = "#version 330 core\n"
                          "\n"
                          "in vec2 texcoord;\n"
                          "out vec4 fragclr;\n"
                          "\n"
                          "uniform sampler2D screen;\n"
                          "\n"
                          "void main() {\n"
                          "    ivec2 dims = textureSize(screen, 0);\n"
                          "    vec2 tc_scaled = texcoord * dims;\n"
                          "    vec2 scale = max(vec2(1.0), 1.0 / fwidth(tc_scaled));\n"
                          "    vec2 f = fract(tc_scaled);\n"
                          "    f = clamp(f * scale, 0, 0.5) + clamp((f - 1) * scale + 0.5, 0, 0.5);\n"
                          "    tc_scaled = floor(tc_scaled) + f;\n"
                          "    fragclr = texture(screen, tc_scaled / dims);\n"
                          "}\n";
static const char candidate[] = {
#embed "main_sharp_linear.frag"
    , 0};

static const char linear[] = {
#embed "main.frag"
    , 0};

static double now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000. + ts.tv_nsec / 1e6;
}

static GLuint compile(GLenum type, const char* code) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &code, 0);
    glCompileShader(s);
    GLint ok;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char l[2048];
        glGetShaderInfoLog(s, sizeof l, 0, l);
        puts(l);
        exit(2);
    }
    return s;
}

static GLuint program(const char* code) {
    GLuint p = glCreateProgram();
    glAttachShader(p, compile(GL_VERTEX_SHADER, vertex));
    glAttachShader(p, compile(GL_FRAGMENT_SHADER, code));
    glLinkProgram(p);
    GLint ok;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        exit(3);
    }
    return p;
}

#define N (1024 * 768 * 4)
static unsigned char a[N], b[N], pixels[240 * 400 * 16 * 4];

// Set SHARP_BASELINE=1 to isolate just the plain-sampler shortcut.
int main(void) {
    int isolate = getenv("SHARP_BASELINE") != NULL;
    EGLDisplay d = eglGetPlatformDisplay(0x31DD, EGL_DEFAULT_DISPLAY, NULL);
    if (!eglInitialize(d, NULL, NULL)) {
        return puts("no egl"), 1;
    }
    eglBindAPI(EGL_OPENGL_API);
    EGLint ca[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE};
    EGLConfig cfg;
    EGLint n;
    eglChooseConfig(d, ca, &cfg, 1, &n);
    EGLint xa[] = {
        EGL_CONTEXT_MAJOR_VERSION,           3,       EGL_CONTEXT_MINOR_VERSION, 3, EGL_CONTEXT_OPENGL_PROFILE_MASK,
        EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    EGLContext ctx = eglCreateContext(d, n ? cfg : NULL, EGL_NO_CONTEXT, xa);
    if (!eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) {
        return puts("no ctx"), 1;
    }
    gladLoadGLLoader((GLADloadproc)eglGetProcAddress);
    printf("%s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
    GLuint fbo, out, src, vao;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glGenTextures(1, &out);
    glBindTexture(GL_TEXTURE_2D, out);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1024, 768, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, out, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        return 4;
    }
    glGenTextures(1, &src);
    glBindTexture(GL_TEXTURE_2D, src);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    for (size_t i = 0; i < sizeof pixels; i++) {
        pixels[i] = rand() >> 9;
    }
    GLuint original = program(ref), sharp = program(candidate), plain = program(linear);
    int ok = 1;
    for (int plus = 0; plus < 2; plus++) {
        for (int scale = 1; scale <= 4; scale++) {
            for (int panel = 0; panel < 2; panel++) {
                int w = plus ? 1024 : 640, h = panel ? w * 3 / 4 : w * 240 / 400, x = 240 * scale,
                    y = (panel ? 320 : 400) * scale;
                glViewport(0, 0, w, h);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, x, y, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
                double times[2] = {};
                // Time both upscaling and downscaling. Draw in ABBA order.
                int loops = scale >= 2 ? 20 : 1;
                for (int k = 0; k < 4; k++) {
                    int j = k == 1 || k == 2;
                    GLuint prog = j ? (h <= x && w <= y ? plain : sharp)
                                    : (isolate ? sharp : original);
                    glUseProgram(prog);
                    if (prog == sharp) {
                        glUniform4f(glGetUniformLocation(prog, "footprint"), x, y, h > x ? (float)h / x : 1,
                                    w > y ? (float)w / y : 1);
                    }
                    glDrawArrays(GL_TRIANGLES, 0, 3);
                    glFinish();
                    double t = now();
                    for (int i = 0; i < loops; i++) {
                        glClear(GL_COLOR_BUFFER_BIT);
                        glDrawArrays(GL_TRIANGLES, 0, 3);
                        glFinish();
                    }
                    times[j] += (now() - t) / (2 * loops);
                    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, j ? b : a);
                }
                int max = 0, diff = 0;
                for (int i = 0; i < w * h * 4; i++) {
                    int v = abs(a[i] - b[i]);
                    if (v > max) {
                        max = v;
                    }
                    if (v) {
                        diff++;
                    }
                }
                printf("%dx%d %dx max %d changed %d/%d %.3f -> %.3f ms\n", w, h, scale, max, diff, w * h * 4, times[0],
                       times[1]);
                if (glGetError() || max > 2) {
                    ok = 0;
                }
            }
        }
    }
    return !ok;
}
