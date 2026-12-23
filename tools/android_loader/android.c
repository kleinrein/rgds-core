// libandroid and EGL over SDL2: one screen for the app, optionally a copy on the lower one as its touch pad.
#include "loader.h"
#include <SDL.h>
#include <GLES3/gl3.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct Options options = {.width = 1024, .height = 768, .shot_frame = -1};

// The screens

static SDL_Window *window, *lower;
static int frame;
static uint32_t first_tick;
static bool finished;

void screen_open(void) {
    SDL_SetHint(SDL_HINT_OPENGL_ES_DRIVER, "1");
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER)) {
        die("SDL: %s", SDL_GetError());
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    int top = SDL_WINDOWPOS_CENTERED_DISPLAY(0), bottom = SDL_WINDOWPOS_CENTERED_DISPLAY(1);
    window = SDL_CreateWindow("app", top, top, options.width, options.height, SDL_WINDOW_OPENGL);
    if (options.second) {
        lower = SDL_CreateWindow("touch", bottom, bottom, options.width, options.height, SDL_WINDOW_OPENGL);
    }
    if (!window || (options.second && !lower)) {
        die("no window: %s", SDL_GetError());
    }
    SDL_GetWindowSize(window, &options.width, &options.height);
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        SDL_GameControllerOpen(i);
    }
}

static void save_shot(const char* suffix) {
    char path[512];
    snprintf(path, sizeof(path), "%s%s", options.shot, suffix);
    int w = options.width, h = options.height;
    SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 24, SDL_PIXELFORMAT_BGR24);
    uint8_t* row = malloc((size_t)w * 4);
    for (int y = 0; s && y < h; y++) {
        glReadPixels(0, h - 1 - y, w, 1, GL_RGBA, GL_UNSIGNED_BYTE, row);
        uint8_t* out = (uint8_t*)s->pixels + y * s->pitch;
        for (int x = 0; x < w; x++) {
            out[x * 3] = row[x * 4 + 2];
            out[x * 3 + 1] = row[x * 4 + 1];
            out[x * 3 + 2] = row[x * 4];
        }
    }
    free(row);
    if (!s || SDL_SaveBMP(s, path)) {
        die("screenshot: %s", SDL_GetError());
    }
    SDL_FreeSurface(s);
}

// Copies the finished frame to the lower screen with blits only, so no shader or vertex state of the app is touched
static void draw_lower(void) {
    static GLuint copy, target;
    SDL_GLContext context = SDL_GL_GetCurrentContext();
    GLint texture, draw, read;
    int w = options.width, h = options.height;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
    GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!copy) {
        glGenTextures(1, &copy);
        glBindTexture(GL_TEXTURE_2D, copy);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, w, h);
        glGenFramebuffers(1, &target);
    }
    glBindTexture(GL_TEXTURE_2D, copy);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, w, h);
    SDL_GL_MakeCurrent(lower, context);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, target);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, copy, 0);
    glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    if (frame == options.shot_frame && options.shot) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        save_shot(".lower.bmp");
    }
    SDL_GL_SwapWindow(lower);
    SDL_GL_MakeCurrent(window, context);
    glBindTexture(GL_TEXTURE_2D, (GLuint)texture);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)draw);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)read);
    if (scissor) {
        glEnable(GL_SCISSOR_TEST);
    }
}

// Frame times for the report: the whole frame, and the app's own part of it (from one swap's end to the next's start)
static uint64_t whole[4096], work[4096], last_end, last_start;

static int by_size(const void* a, const void* b) {
    uint64_t x = *(const uint64_t*)a, y = *(const uint64_t*)b;
    return (x > y) - (x < y);
}

static void report_times(const char* what, uint64_t* times, int count) {
    double ms = 1000.0 / (double)SDL_GetPerformanceFrequency();
    qsort(times, (size_t)count, sizeof(*times), by_size);
    SAY("%s: median %.2f ms, 95%% within %.2f ms, longest %.2f ms", what, (double)times[count / 2] * ms,
        (double)times[count * 95 / 100] * ms, (double)times[count - 1] * ms);
}

void screen_swap(void) {
    uint64_t start = SDL_GetPerformanceCounter();
    if (frame && frame <= (int)COUNT(whole)) {
        whole[frame - 1] = start - last_start;
        work[frame - 1] = start - last_end;
    }
    last_start = start;
    if (!frame) {
        first_tick = SDL_GetTicks();
    }
    if (frame == options.shot_frame && options.shot) {
        save_shot("");
    }
    if (lower && !(frame % options.second)) {
        draw_lower();
    }
    SDL_GL_SwapWindow(window);
    last_end = SDL_GetPerformanceCounter();
    if (++frame == options.frames) {
        uint32_t spent = SDL_GetTicks() - first_tick;
        SAY("%d frames in %u ms (%.1f a second), GL error 0x%x", frame, spent, (frame - 1) * 1000.0 / (spent + !spent),
            glGetError());
        int timed = frame - 1 < (int)COUNT(whole) ? frame - 1 : (int)COUNT(whole);
        if (timed > 0) {
            report_times("frame", whole, timed);
            report_times("app part", work, timed);
        }
        finished = true;
    }
}

bool screen_done(void) {
    return finished;
}

void screen_context(void) {
    if (!SDL_GL_CreateContext(window)) {
        die("no GLES 3 context: %s", SDL_GetError());
    }
    SAY("%s, %s", glGetString(GL_VERSION), glGetString(GL_RENDERER));
}

// EGL for apps that make their own context. Handles are ours; SDL owns the real display, so this works on KMS, a DRM
// lease or X11 alike.
#define DISPLAY ((void*)1)
#define CONFIG ((void*)2)

static void* e_display(void* native) {
    (void)native;
    return DISPLAY;
}

static unsigned e_initialize(void* display, int* major, int* minor) {
    (void)display;
    if (major) {
        *major = 1;
    }
    if (minor) {
        *minor = 4;
    }
    return 1;
}

static unsigned e_choose(void* display, const int* want, void** configs, int size, int* count) {
    (void)display, (void)want;
    if (configs && size) {
        configs[0] = CONFIG;
    }
    *count = 1;
    return 1;
}

static unsigned e_config(void* display, void* config, int name, int* value) {
    (void)display, (void)config;
    // colour sizes, depth, stencil, native visual (RGBA_8888)
    *value = name >= 0x3021 && name <= 0x3024 ? 8 : name == 0x3025 ? 24 : name == 0x3026 ? 0 : name == 0x302e ? 1 : 0;
    return 1;
}

static void* e_context(void* display, void* config, void* share, const int* want) {
    (void)display, (void)config, (void)want;
    if (share) {
        SAY("shared EGL contexts are not supported yet");
        return NULL;
    }
    SDL_GLContext context = SDL_GL_CreateContext(window);
    if (context) {
        SAY("%s, %s", glGetString(GL_VERSION), glGetString(GL_RENDERER));
        SDL_GL_MakeCurrent(window, NULL);
    }
    return context;
}

static void* e_surface(void* display, void* config, void* native, const int* want) {
    (void)display, (void)config, (void)native, (void)want;
    return window;
}

static unsigned e_current(void* display, void* draw, void* read, void* context) {
    (void)display, (void)read;
    return !SDL_GL_MakeCurrent(draw ? window : NULL, context);
}

static unsigned e_query(void* display, void* surface, int name, int* value) {
    (void)display, (void)surface;
    *value = name == 0x3057 ? options.width : name == 0x3056 ? options.height : 0;
    return 1;
}

static unsigned e_swap(void* display, void* surface) {
    (void)display, (void)surface;
    screen_swap();
    return 1;
}

static unsigned e_interval(void* display, int interval) {
    (void)display;
    return !SDL_GL_SetSwapInterval(interval);
}

static unsigned e_destroy_context(void* display, void* context) {
    (void)display;
    SDL_GL_DeleteContext(context);
    return 1;
}

static unsigned e_yes(void) {
    return 1;
}

static int e_error(void) {
    return 0x3000;
}

static const char* e_string(void) {
    return "";
}

// Loopers: one a thread, a list of descriptors to wait on

typedef struct {
    struct {
        int fd, ident, events;
        int (*callback)(int, int, void*);
        void* data;
    } entries[16];

    int count, wake[2];
} Looper;

static pthread_key_t looper_key;
static pthread_once_t looper_once = PTHREAD_ONCE_INIT;

static void looper_init(void) {
    pthread_key_create(&looper_key, NULL);
}

static Looper* looper_mine(void) {
    pthread_once(&looper_once, looper_init);
    return pthread_getspecific(looper_key);
}

static Looper* looper_prepare(int flags) {
    (void)flags;
    Looper* looper = looper_mine();
    if (!looper) {
        looper = calloc(1, sizeof(*looper));
        if (!looper || pipe2(looper->wake, O_NONBLOCK | O_CLOEXEC)) {
            die("no looper");
        }
        pthread_setspecific(looper_key, looper);
    }
    return looper;
}

static int looper_remove(Looper* looper, int fd) {
    for (int i = 0; i < looper->count; i++) {
        if (looper->entries[i].fd == fd) {
            looper->entries[i] = looper->entries[--looper->count];
            return 1;
        }
    }
    return 0;
}

static int looper_add(Looper* looper, int fd, int ident, int events, int (*callback)(int, int, void*), void* data) {
    looper_remove(looper, fd);
    if (looper->count == COUNT(looper->entries)) {
        return -1;
    }
    int i = looper->count++;
    looper->entries[i].fd = fd;
    looper->entries[i].ident = callback ? -2 : ident;
    looper->entries[i].events = events; // ALOOPER_EVENT_INPUT and _OUTPUT are 1 and 2
    looper->entries[i].callback = callback;
    looper->entries[i].data = data;
    return 1;
}

static void looper_wake(Looper* looper) {
    (void)!write(looper->wake[1], "", 1);
}

static int looper_poll(int timeout, int* fd, int* events, void** data) {
    Looper* looper = looper_prepare(0);
    struct pollfd wait[COUNT(looper->entries) + 1];
    int count = looper->count;
    for (int i = 0; i < count; i++) {
        int want = looper->entries[i].events;
        wait[i] =
            (struct pollfd){looper->entries[i].fd, (short)((want & 1 ? POLLIN : 0) | (want & 2 ? POLLOUT : 0)), 0};
    }
    wait[count] = (struct pollfd){looper->wake[0], POLLIN, 0};
    int ready = poll(wait, (nfds_t)count + 1, timeout);
    if (ready <= 0) {
        return ready ? -4 : -3; // ERROR, TIMEOUT
    }
    char drop[16];
    if (wait[count].revents && read(looper->wake[0], drop, sizeof(drop)) > 0) {
        return -1; // WAKE
    }
    for (int i = 0; i < count; i++) {
        int got = (wait[i].revents & POLLIN ? 1 : 0) | (wait[i].revents & POLLOUT ? 2 : 0);
        if (!wait[i].revents) {
            continue;
        }
        if (looper->entries[i].callback) {
            if (!looper->entries[i].callback(wait[i].fd, got, looper->entries[i].data)) {
                looper_remove(looper, wait[i].fd);
            }
            return -2; // CALLBACK
        }
        if (fd) {
            *fd = wait[i].fd;
        }
        if (events) {
            *events = got;
        }
        if (data) {
            *data = looper->entries[i].data;
        }
        return looper->entries[i].ident;
    }
    return -4;
}

// Input: events travel as pointers through a pipe, so the queue is something a looper can wait on

typedef struct {
    int type, source, action, key;
    float x, y, axes[2];
} Event;

typedef struct {
    int pipe[2];
} Queue;

static Queue queue;

enum {
    KEY = 1,
    MOTION = 2,
    TOUCHSCREEN = 0x1002,
    GAMEPAD = 0x501,
    JOYSTICK = 0x1000010
};

static void post(Event event) {
    Event* sent = malloc(sizeof(*sent));
    *sent = event;
    if (write(queue.pipe[1], &sent, sizeof(sent)) != sizeof(sent)) {
        free(sent);
    }
}

static void touch(int action, float x, float y) {
    post((Event){.type = MOTION, .source = TOUCHSCREEN, .action = action, .x = x, .y = y});
}

void input_pump(void) {
    static bool held;
    static int seen = -1;
    static float stick[2];
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        float w = (float)options.width, h = (float)options.height;
        if (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP) {
            held = e.type == SDL_MOUSEBUTTONDOWN;
            touch(!held, (float)e.button.x, (float)e.button.y);
        } else if (e.type == SDL_MOUSEMOTION && held) {
            touch(2, (float)e.motion.x, (float)e.motion.y);
        } else if (e.type == SDL_FINGERDOWN || e.type == SDL_FINGERUP || e.type == SDL_FINGERMOTION) {
            // one finger for now: the first to land
            if (e.type == SDL_FINGERDOWN) {
                SAY("touch %.0f,%.0f", e.tfinger.x * w, e.tfinger.y * h);
            }
            touch(e.type == SDL_FINGERDOWN ? 0 : e.type == SDL_FINGERUP ? 1 : 2, e.tfinger.x * w, e.tfinger.y * h);
        } else if (e.type == SDL_CONTROLLERBUTTONDOWN || e.type == SDL_CONTROLLERBUTTONUP) {
            // A B X Y, Select, guide, Start, sticks, shoulders, D-pad: SDL's order to Android key codes
            static const int keys[] = {96, 97, 99, 100, 109, 110, 108, 106, 107, 102, 103, 19, 20, 21, 22};
            if (e.cbutton.button < COUNT(keys)) {
                SAY("button %d %s", e.cbutton.button, e.type == SDL_CONTROLLERBUTTONUP ? "up" : "down");
                post((Event){.type = KEY,
                             .source = GAMEPAD,
                             .action = e.type == SDL_CONTROLLERBUTTONUP,
                             .key = keys[e.cbutton.button]});
            }
        } else if (e.type == SDL_CONTROLLERAXISMOTION && e.caxis.axis < 2) {
            stick[e.caxis.axis] = (float)e.caxis.value / 32768.0f;
            post((Event){.type = MOTION, .source = JOYSTICK, .action = 2, .axes = {stick[0], stick[1]}});
        } else if (e.type == SDL_QUIT) {
            finished = true;
        }
    }
    int now = __atomic_load_n(&frame, __ATOMIC_RELAXED);
    for (; seen < now; seen++) {
        for (int i = 0; i < options.tap_count; i++) {
            int since = seen + 1 - options.taps[i].frame;
            if (!since || since == options.taps[i].length) {
                touch(!!since, (float)options.taps[i].x, (float)options.taps[i].y);
            }
        }
    }
}

static void queue_attach(Queue* q, Looper* looper, int ident, int (*callback)(int, int, void*), void* data) {
    looper_add(looper, q->pipe[0], ident, 1, callback, data);
}

static void queue_detach(Queue* q) {
    looper_remove(looper_prepare(0), q->pipe[0]);
}

static int queue_get(Queue* q, Event** event) {
    return read(q->pipe[0], event, sizeof(*event)) == sizeof(*event) ? 0 : -1;
}

static int queue_predispatch(Queue* q, Event* event) {
    (void)q, (void)event;
    return 0;
}

static void queue_finish(Queue* q, Event* event, int handled) {
    (void)q, (void)handled;
    free(event);
}

static int event_type(const Event* e) {
    return e->type;
}

static int event_source(const Event* e) {
    return e->source;
}

static int event_action(const Event* e) {
    return e->action;
}

static int event_key(const Event* e) {
    return e->key;
}

static float event_x(const Event* e, size_t pointer) {
    return pointer ? 0 : e->x;
}

static float event_y(const Event* e, size_t pointer) {
    return pointer ? 0 : e->y;
}

static float event_axis(const Event* e, int axis, size_t pointer) {
    if (e->source == TOUCHSCREEN) {
        return axis == 0 ? event_x(e, pointer) : axis == 1 ? event_y(e, pointer) : 0;
    }
    return axis == 0 || axis == 1 ? e->axes[axis] : 0;
}

static size_t one(void) {
    return 1;
}

static int zero(void) {
    return 0;
}

// Assets and the device's configuration

typedef struct {
    uint8_t* data;
    size_t size, at;
} Asset;

void* asset_manager(void) {
    return &options;
}

static void* asset_from_java(void* env, void* object) {
    (void)env, (void)object;
    return asset_manager();
}

static Asset* asset_open(void* manager, const char* name, int mode) {
    (void)manager, (void)mode;
    char path[512];
    Asset asset = {0};
    snprintf(path, sizeof(path), "assets/%s", name);
    asset.data = apk_read(options.apk, path, &asset.size);
    if (!asset.data) {
        return NULL;
    }
    Asset* made = malloc(sizeof(*made));
    *made = asset;
    return made;
}

static int asset_read(Asset* a, void* out, size_t count) {
    count = count > a->size - a->at ? a->size - a->at : count;
    memcpy(out, a->data + a->at, count);
    a->at += count;
    return (int)count;
}

static long asset_seek(Asset* a, long offset, int whence) {
    long at = offset + (whence == SEEK_SET ? 0 : (long)(whence == SEEK_CUR ? a->at : a->size));
    if (at < 0 || (size_t)at > a->size) {
        return -1;
    }
    a->at = (size_t)at;
    return at;
}

static long asset_length(Asset* a) {
    return (long)a->size;
}

static const void* asset_buffer(Asset* a) {
    return a->data;
}

static void asset_close(Asset* a) {
    free(a->data);
    free(a);
}

static void* config_new(void) {
    return calloc(1, 64);
}

static void config_text(void* config, char* out) {
    (void)config;
    memcpy(out, "en", 2);
}

static int config_sdk(void) {
    return 28;
}

static int config_density(void) {
    return 240;
}

static int config_landscape(void) {
    return 2;
}

static int window_width(void) {
    return options.width;
}

static int window_height(void) {
    return options.height;
}

// NativeActivity: the start-up calls Android's own Java class would make (android/native_activity.h)

typedef struct NativeActivity NativeActivity;

typedef struct {
    void (*start)(NativeActivity*);
    void (*resume)(NativeActivity*);
    void* (*save_state)(NativeActivity*, size_t*);
    void (*pause)(NativeActivity*);
    void (*stop)(NativeActivity*);
    void (*destroy)(NativeActivity*);
    void (*focus)(NativeActivity*, int);
    void (*window_created)(NativeActivity*, void*);
    void (*window_resized)(NativeActivity*, void*);
    void (*window_redraw)(NativeActivity*, void*);
    void (*window_destroyed)(NativeActivity*, void*);
    void (*queue_created)(NativeActivity*, Queue*);
    void (*queue_destroyed)(NativeActivity*, Queue*);
    void (*rect)(NativeActivity*, const void*);
    void (*configuration)(NativeActivity*);
    void (*low_memory)(NativeActivity*);
} Callbacks;

struct NativeActivity {
    Callbacks* callbacks;
    void *vm, *env, *object;
    const char *internal, *external;
    int sdk;
    void *instance, *assets;
    const char* obb;
};

void run_native_activity(void* on_create) {
    static Callbacks calls;
    static NativeActivity activity;
    activity = (NativeActivity){&calls,          jni_vm(),     jni_env(),    jni_object("android/app/NativeActivity"),
                                options.data,    options.data, config_sdk(), NULL,
                                asset_manager(), options.data};
    if (pipe2(queue.pipe, O_NONBLOCK | O_CLOEXEC)) {
        die("no input queue");
    }
    looper_prepare(0);
    ((void (*)(NativeActivity*, void*, size_t))on_create)(&activity, NULL, 0);
#define CALL(name, ...)                                                                                                \
    if (calls.name) {                                                                                                  \
        calls.name(&activity, ##__VA_ARGS__);                                                                          \
    }
    CALL(start)
    CALL(resume)
    CALL(queue_created, &queue)
    CALL(window_created, window)
    CALL(focus, 1)
    while (!finished) {
        input_pump();
        looper_poll(2, NULL, NULL, NULL);
    }
}

#define S(name, function) {name, (void*)(function)}
const Shim android_shims[] = {
    S("eglGetDisplay", e_display),
    S("eglInitialize", e_initialize),
    S("eglChooseConfig", e_choose),
    S("eglGetConfigAttrib", e_config),
    S("eglCreateContext", e_context),
    S("eglCreateWindowSurface", e_surface),
    S("eglMakeCurrent", e_current),
    S("eglQuerySurface", e_query),
    S("eglSwapBuffers", e_swap),
    S("eglSwapInterval", e_interval),
    S("eglDestroyContext", e_destroy_context),
    S("eglDestroySurface", e_yes),
    S("eglTerminate", e_yes),
    S("eglBindAPI", e_yes),
    S("eglGetError", e_error),
    S("eglQueryString", e_string),
    S("eglGetCurrentContext", SDL_GL_GetCurrentContext),
    S("eglGetProcAddress", SDL_GL_GetProcAddress),
    S("ALooper_prepare", looper_prepare),
    S("ALooper_forThread", looper_mine),
    S("ALooper_addFd", looper_add),
    S("ALooper_removeFd", looper_remove),
    S("ALooper_wake", looper_wake),
    S("ALooper_pollAll", looper_poll),
    S("ALooper_pollOnce", looper_poll),
    S("ALooper_acquire", zero),
    S("ALooper_release", zero),
    S("AInputQueue_attachLooper", queue_attach),
    S("AInputQueue_detachLooper", queue_detach),
    S("AInputQueue_getEvent", queue_get),
    S("AInputQueue_preDispatchEvent", queue_predispatch),
    S("AInputQueue_finishEvent", queue_finish),
    S("AInputEvent_getType", event_type),
    S("AInputEvent_getSource", event_source),
    S("AInputEvent_getDeviceId", one),
    S("AKeyEvent_getAction", event_action),
    S("AKeyEvent_getKeyCode", event_key),
    S("AMotionEvent_getAction", event_action),
    S("AMotionEvent_getPointerCount", one),
    S("AMotionEvent_getPointerId", zero),
    S("AMotionEvent_getX", event_x),
    S("AMotionEvent_getY", event_y),
    S("AMotionEvent_getAxisValue", event_axis),
    S("AAssetManager_fromJava", asset_from_java),
    S("AAssetManager_open", asset_open),
    S("AAsset_read", asset_read),
    S("AAsset_seek", asset_seek),
    S("AAsset_getLength", asset_length),
    S("AAsset_getBuffer", asset_buffer),
    S("AAsset_close", asset_close),
    S("ANativeWindow_getWidth", window_width),
    S("ANativeWindow_getHeight", window_height),
    S("ANativeWindow_setBuffersGeometry", zero),
    S("AConfiguration_new", config_new),
    S("AConfiguration_delete", free),
    S("AConfiguration_fromAssetManager", zero),
    S("AConfiguration_getLanguage", config_text),
    S("AConfiguration_getCountry", config_text),
    S("AConfiguration_getSdkVersion", config_sdk),
    S("AConfiguration_getDensity", config_density),
    S("AConfiguration_getOrientation", config_landscape),
    S("AConfiguration_getMcc", zero),
    S("AConfiguration_getMnc", zero),
    S("AConfiguration_getKeyboard", zero),
    S("AConfiguration_getKeysHidden", zero),
    S("AConfiguration_getNavHidden", zero),
    S("AConfiguration_getNavigation", zero),
    S("AConfiguration_getScreenLong", zero),
    S("AConfiguration_getScreenSize", zero),
    S("AConfiguration_getTouchscreen", zero),
    S("AConfiguration_getUiModeNight", zero),
    S("AConfiguration_getUiModeType", zero),
    {0},
};
