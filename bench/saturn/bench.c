/* Runs a Saturn core on bench/saturn/make_rom.py's ROM with a GL that draws nothing: what the processors cost, and
 * whether their sums are still right.  bench CORE.so DIR FRAMES [key=value ...]   DIR holds saturn_bios.bin.
 * BENCH_SAMPLE=file: where the time goes, a program counter a line (see profile.py). BENCH_RAM=file: high RAM at the
 * end (see make_fuzz.py). BENCH_PICTURES=1: a sum of all the GPU was given, which makes the times useless; 2: its uploads too,
 * 3: each quad (quads_compare.py). BENCH_STATE=n: every n frames back to the state of n / 2 frames ago; the sums must stay. */
#define _GNU_SOURCE
#include "libretro.h"
#include <dlfcn.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>
static struct retro_hw_render_callback hw;
static const char *dir, **options;
static int option_count, pictures;
static uintptr_t samples[1 << 18];
static volatile int sampled;

static void log_line(enum retro_log_level l, const char* f, ...) {
    va_list a;
    va_start(a, f);
    if (getenv("BENCH_LOG")) {
        vfprintf(stderr, f, a);
    }
    va_end(a);
}

static bool env(unsigned c, void* d) {
    switch (c) {
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
        ((struct retro_log_callback*)d)->log = log_line;
        return true;
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        *(const char**)d = dir;
        return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
        return true;
    case RETRO_ENVIRONMENT_SET_HW_RENDER:
        hw = *(struct retro_hw_render_callback*)d;
        {
            void* h = dlopen("libGLESv2.so.2", RTLD_NOW);
            extern uintptr_t fb(void);
            extern retro_proc_address_t proc(const char*);
            ((struct retro_hw_render_callback*)d)->get_proc_address = proc;
            ((struct retro_hw_render_callback*)d)->get_current_framebuffer = fb;
            (void)h;
        }
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        struct retro_variable* v = d;
        for (int i = 0; i < option_count; i++) {
            size_t n = strlen(v->key);
            if (!strncmp(options[i], v->key, n) && options[i][n] == '=') {
                v->value = options[i] + n + 1;
                return true;
            }
        }
        return false;
    }
    }
    return false;
}

uintptr_t fb(void) {
    return 0;
}

retro_proc_address_t proc(const char* name) {
    return (retro_proc_address_t)dlsym(RTLD_DEFAULT, name);
}

static void video(const void* p, unsigned w, unsigned h, size_t n) {
    pictures += p != NULL;
}

static uint64_t heard;

static void one(int16_t l, int16_t r) {
    heard = heard * 31 + (uint16_t)l * 7 + (uint16_t)r;
}

static size_t many(const int16_t* s, size_t n) {
    for (size_t i = 0; i < n * 2; i++) {
        heard = heard * 31 + (uint16_t)s[i];
    }
    return n;
}

static void poll(void) {}

static int16_t state(unsigned a, unsigned b, unsigned c, unsigned d) {
    return 0;
}

extern unsigned long gl_calls, gl_errors, gl_sent, gl_draws, gl_sum(void); /* gl_stub.py */
extern void gl_watch(int);

static double now(clockid_t c) {
    struct timespec t;
    clock_gettime(c, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static void sample(int s, siginfo_t* i, void* u) {
    int n = __sync_fetch_and_add(&sampled, 1);
#ifdef __aarch64__
    if (n < (int)(sizeof samples / sizeof *samples)) {
        samples[n] = ((ucontext_t*)u)->uc_mcontext.pc | (uintptr_t)(gettid() != getpid()) << 56;
    }
#endif
}

static uint32_t word(const uint16_t* ram, uint32_t at) {
    at = (at & 0xFFFFF) / 2;
    return (uint32_t)ram[at] << 16 | ram[at + 1];
}

int main(int n, char** v) {
    dir = v[2];
    options = (const char**)v + 4;
    option_count = n - 4;
    void* h = dlopen(v[1], RTLD_NOW);
    if (!h) {
        puts(dlerror());
        return 1;
    }
#define S(t, x, a) t(*x) a = dlsym(h, #x)
    S(void, retro_set_environment, (retro_environment_t));
    S(void, retro_set_video_refresh, (retro_video_refresh_t));
    S(void, retro_set_audio_sample, (retro_audio_sample_t));
    S(void, retro_set_audio_sample_batch, (retro_audio_sample_batch_t));
    S(void, retro_set_input_poll, (retro_input_poll_t));
    S(void, retro_set_input_state, (retro_input_state_t));
    S(void, retro_init, (void));
    S(bool, retro_load_game, (const struct retro_game_info*));
    S(void, retro_run, (void));
    S(void*, retro_get_memory_data, (unsigned));
    S(size_t, retro_serialize_size, (void));
    S(bool, retro_serialize, (void*, size_t));
    S(bool, retro_unserialize, (const void*, size_t));
    retro_set_environment(env);
    retro_set_video_refresh(video);
    retro_set_audio_sample(one);
    retro_set_audio_sample_batch(many);
    retro_set_input_poll(poll);
    retro_set_input_state(state);
    retro_init();
    char path[4096];
    snprintf(path, sizeof path, "%s/game.cue", dir);
    struct retro_game_info game = {.path = path};
    if (!retro_load_game(&game)) {
        puts("not loaded");
        return 1;
    }
    hw.context_reset();
    const uint16_t* ram = retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
    int frames = atoi(v[3]);
    for (int i = 0; i < 60; i++) {
        retro_run(); /* the start, not timed */
    }
    uint32_t game_from = word(ram, 0x06003024);
    FILE* out = getenv("BENCH_SAMPLE") ? fopen(getenv("BENCH_SAMPLE"), "w") : NULL;
    if (out) {
        struct sigaction a = {.sa_sigaction = sample, .sa_flags = SA_SIGINFO | SA_RESTART};
        sigaction(SIGPROF, &a, NULL);
        struct itimerval t = {{0, 1000}, {0, 1000}};
        setitimer(ITIMER_PROF, &t, NULL);
    }
    double wall = now(CLOCK_MONOTONIC), mine = now(CLOCK_THREAD_CPUTIME_ID), all = now(CLOCK_PROCESS_CPUTIME_ID);
    uint32_t sum = 0;
    gl_watch(getenv("BENCH_PICTURES") ? atoi(getenv("BENCH_PICTURES")) : 0);
    gl_calls = gl_errors = gl_sent = gl_draws = 0;
    const int every = getenv("BENCH_STATE") ? atoi(getenv("BENCH_STATE")) : 0;
    void* kept = NULL;
    size_t kept_size = 0;
    int back = 0;
    for (int i = 0; i < frames; i++) {
        retro_run();
        if (every && i % every == every / 2) {
            free(kept);
            kept = malloc(kept_size = retro_serialize_size());
            if (!retro_serialize(kept, kept_size)) {
                puts("a state wasn't saved");
                return 1;
            }
        } else if (every && kept && i % every == every - 1) {
            const uint32_t before = word(ram, 0x06003024);
            if (!retro_unserialize(kept, kept_size)) {
                puts("a state wasn't loaded");
                return 1;
            }
            back += word(ram, 0x06003024) < before;
        }
    }
    if (every) {
        printf("states of %zu bytes, went back %d times\n", kept_size, back);
    }
    wall = now(CLOCK_MONOTONIC) - wall;
    mine = now(CLOCK_THREAD_CPUTIME_ID) - mine;
    all = now(CLOCK_PROCESS_CPUTIME_ID) - all;
    uint32_t done = word(ram, 0x06003024);
    printf("GL a frame: %lu calls, %lu of them glGetError, %lu draws, %lu KB sent", gl_calls / frames,
           gl_errors / frames, gl_draws / frames, gl_sent / 1024 / frames);
    if (getenv("BENCH_PICTURES")) {
        printf(" | pictures %016lx", gl_sum());
    }
    puts("");
    if (getenv("BENCH_RAM")) {
        FILE* all_ram = fopen(getenv("BENCH_RAM"), "wb");
        fwrite(ram, 1, 1 << 20, all_ram);
        fclose(all_ram);
    }
    for (uint32_t f = 1; f <= 200; f++) {
        sum = sum * 31 + word(ram, 0x06003100 + f * 4);
    }
    printf("wall %.3f  main %.3f  others %.3f ms a frame | game frames %u of %d | sums(1-200) %08x%s | pictures %d\n",
           wall / frames, mine / frames, (all - mine) / frames, done - game_from, frames, sum,
           done >= 200 && done < 256 ? "" : " (not comparable)", pictures);
    if (out) {
        struct itimerval t = {{0, 0}, {0, 0}};
        setitimer(ITIMER_PROF, &t, NULL);
        for (int i = 0; i < sampled && i < (int)(sizeof samples / sizeof *samples); i++) {
            Dl_info d;
            uintptr_t pc = samples[i] & 0xFFFFFFFFFFFFFFull;
            int other = samples[i] >> 56 != 0;
            if (dladdr((void*)pc, &d) && d.dli_fname) {
                fprintf(out, "%d %s %lx\n", other,
                        strrchr(d.dli_fname, '/') ? strrchr(d.dli_fname, '/') + 1 : d.dli_fname,
                        (long)(pc - (uintptr_t)d.dli_fbase));
            } else {
                fprintf(out, "%d jit 0\n", other);
            }
        }
        fclose(out);
    }
    fflush(stdout);
    _exit(0);
}
