// Linux benchmark only. LD_PRELOAD this library on rgds-play, with the
// ARMSX2 state adapter. Count calls to SDL, not physical panel scans.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

typedef struct SDL_Renderer SDL_Renderer;
typedef struct SDL_Window SDL_Window;
static unsigned long latest;
static unsigned int updates;

// retro_run and SDL_RenderPresent run on the same frontend thread.
void rgds_arm_step(unsigned long frame, unsigned int pictures) {
    latest = frame;
    updates += pictures;
}

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + t.tv_nsec * 1e-9;
}

void SDL_RenderPresent(SDL_Renderer *renderer) {
    static void (*present)(SDL_Renderer *);
    static SDL_Window *(*window)(SDL_Renderer *);
    static int (*display)(SDL_Window *);
    static int (*flush)(SDL_Renderer *);
    static int skip;
    static unsigned long last[2];
    static unsigned int shown[2];
    if (!present) {
        present = dlsym(RTLD_NEXT, "SDL_RenderPresent");
        window = dlsym(RTLD_NEXT, "SDL_RenderGetWindow");
        display = dlsym(RTLD_NEXT, "SDL_GetWindowDisplayIndex");
        flush = dlsym(RTLD_NEXT, "SDL_RenderFlush");
        const char *option = getenv("RGDS_ARM_SKIP_DUPES");
        skip = option && option[0] == '1' && !option[1];
        if (!present) abort();
    }
    SDL_Window *win = latest && window && display ? window(renderer) : NULL;
    const int index = win ? display(win) : -1;
    const double start = now();
    if (skip && flush && index >= 0 && index < 2) {
        // Suppress at most one intervening field. Always swap on a new
        // picture, a paused UI redraw or a discontinuity in the replay.
        if (last[index] && latest == last[index] + 1 && shown[index] == updates &&
            flush(renderer) == 0) {
            last[index] = 0;
            fprintf(stderr, "armrepeat %d %lu %u %.6f %.6f\n", index, latest, updates, start, now());
            return;
        }
        last[index] = latest;
        shown[index] = updates;
    }
    present(renderer);
    const double finish = now();
    if (win) {
        fprintf(stderr, "armpresent %d %lu %u %.6f %.6f\n", index, latest, updates, start, finish);
    }
}
