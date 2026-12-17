// Offscreen 2x Mario Kart 7 / Ultra Sun probe for the fixed-scale Peel 0.2.0 libretro core.
// Build with the matching libretro.h and azahar_libretro.so. Use a private
// working directory with core-options.cfg, save/ and system/. No audio device.
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <libretro.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static struct retro_hw_render_callback hw;

static struct {
    char key[100], val[100];
} options[128];

static int count, tick, frames;
// One extra press puts a new Ultra Sun profile on Kukui's matching dialogue.
static int hold_from = 2700;
static GLuint target;
static char save[4096], system_dir[4096];

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

static void log_message(enum retro_log_level level, const char* fmt, ...) {
    if (level < RETRO_LOG_WARN) {
        return;
    }
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
}

static uintptr_t framebuffer(void) {
    return target;
}

static retro_proc_address_t proc(const char* name) {
    return (retro_proc_address_t)eglGetProcAddress(name);
}

static bool env(unsigned cmd, void* data) {
    switch (cmd) {
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
        *(const char**)data = system_dir;
        return true;
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        *(const char**)data = save;
        return true;
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
        ((struct retro_log_callback*)data)->log = log_message;
        return true;
    case RETRO_ENVIRONMENT_GET_CAN_DUPE:
        *(bool*)data = true;
        return true;
    case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
        *(unsigned*)data = RETRO_HW_CONTEXT_OPENGLES3;
        return true;
    case RETRO_ENVIRONMENT_SET_HW_RENDER: {
        struct retro_hw_render_callback* cb = data;
        if (cb->context_type != RETRO_HW_CONTEXT_OPENGLES3 && cb->context_type != RETRO_HW_CONTEXT_OPENGLES_VERSION) {
            return false;
        }
        cb->get_proc_address = proc;
        cb->get_current_framebuffer = framebuffer;
        hw = *cb;
        return true;
    }
    case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
        *(unsigned*)data = 2;
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        *(bool*)data = false;
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        struct retro_variable* var = data;
        var->value = NULL;
        for (int i = 0; i < count; ++i) {
            if (!strcmp(var->key, options[i].key)) {
                var->value = options[i].val;
                return true;
            }
        }
        return false;
    }
    case RETRO_ENVIRONMENT_SET_HW_SHARED_CONTEXT:
    case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2:
    case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
    case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
    case RETRO_ENVIRONMENT_SET_GEOMETRY:
    case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
        return true;
    case RETRO_ENVIRONMENT_SHUTDOWN:
        exit(3);
    default:
        return false;
    }
}

static void poll_input(void) {}

static int16_t buttons(unsigned port, unsigned device, unsigned index, unsigned id) {
    (void)index;
    if (port || device != RETRO_DEVICE_JOYPAD || tick < 600 || (tick < hold_from && (tick - 600) % 45 >= 8)) {
        return 0;
    }
    if (id == RETRO_DEVICE_ID_JOYPAD_MASK) {
        return 1 << RETRO_DEVICE_ID_JOYPAD_A;
    }
    return id == RETRO_DEVICE_ID_JOYPAD_A;
}

static void silent(int16_t l, int16_t r) {
    (void)l;
    (void)r;
}

static size_t discard_audio(const int16_t* samples, size_t n) {
    (void)samples;
    return n;
}

static void video(const void* frame, unsigned w, unsigned h, size_t pitch) {
    (void)pitch;
    if (!frame) {
        return;
    }
    if (frame != RETRO_HW_FRAME_BUFFER_VALID || w != 800 || h != 960) {
        fprintf(stderr, "Unexpected frame %ux%u\n", w, h);
        exit(4);
    }
    frames++;
}

int main(int argc, char** argv) {
    if (argc == 3 && !strcmp(argv[2], "--ultra-sun")) {
        hold_from = 2745;
    } else if (argc != 2) {
        fprintf(stderr, "usage: probe ROM [--ultra-sun]\n");
        return 1;
    }
    if (!realpath("save", save) || !realpath("system", system_dir)) {
        return 1;
    }
    FILE* cfg = fopen("core-options.cfg", "r");
    char line[512];
    if (!cfg) {
        return 1;
    }
    while (count < 128 && fgets(line, sizeof line, cfg)) {
        if (sscanf(line, " %99[^ =] = \"%99[^\"]\"", options[count].key, options[count].val) == 2) {
            count++;
        }
    }
    fclose(cfg);

    EGLDisplay display = eglGetPlatformDisplay(0x31DD /* surfaceless Mesa */, NULL, NULL);
    if (!eglInitialize(display, NULL, NULL) || !eglBindAPI(EGL_OPENGL_ES_API)) {
        return 2;
    }
    EGLint attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    EGLContext ctx = eglCreateContext(display, (EGLConfig)0, EGL_NO_CONTEXT, attrs);
    if (!eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) {
        return 2;
    }
    fprintf(stderr, "GPU %s %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
    retro_set_environment(env);
    retro_init();
    retro_set_video_refresh(video);
    retro_set_input_poll(poll_input);
    retro_set_input_state(buttons);
    retro_set_audio_sample(silent);
    retro_set_audio_sample_batch(discard_audio);
    struct retro_game_info game = {.path = argv[1]};
    if (!retro_load_game(&game) || !hw.context_reset) {
        return 3;
    }
    GLuint tex;
    glGenFramebuffers(1, &target);
    glBindFramebuffer(GL_FRAMEBUFFER, target);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 800, 960);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        return 4;
    }
    hw.context_reset();
    double begin = 0, last = 0;
    const int windows = getenv("SPIKE_BENCH_WINDOWS") != NULL;
    for (tick = 0; tick < 4800; ++tick) {
        if (tick == 3600) {
            glFinish();
            frames = 0;
            last = begin = now();
        }
        retro_run();
        glFlush();
        if (windows && tick >= 3600 && (tick + 1) % 60 == 0) {
            glFinish();
            double t = now();
            fprintf(stderr, "CORE_WINDOW tick=%d seconds=%.6f\n", tick + 1, t - last);
            last = t;
        }
    }
    if (!windows) {
        glFinish();
    }
    double elapsed = (windows ? last : now()) - begin;
    fprintf(stderr, "LIBRETRO_OFFSCREEN ticks=1200 frames=%d seconds=%.6f hz=%.3f\n", frames, elapsed, 1200 / elapsed);
    glBindFramebuffer(GL_FRAMEBUFFER, target);
    static unsigned char pixels[960][800][4];
    glReadPixels(0, 0, 800, 960, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    if (glGetError()) {
        return 5;
    }
    FILE* out = fopen("last.rgba", "wb");
    if (!out || fwrite(pixels, sizeof pixels, 1, out) != 1 || fclose(out)) {
        return 6;
    }
    retro_unload_game();
    retro_deinit();
    return frames != 1200;
}
