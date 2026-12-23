// Vice City (US v4.00) at 30 pictures a second: far models are left out while a scene is too heavy, and only when that is
// not enough it draws 20. Part of core.so and armstate.so. ps2_vice_pace.sh auto makes the game's main loop wait for as many vblanks as the word at PACE_WORD
// says; this file sets the word once a field. The game scales its simulation by the time that passed, so its speed
// does not follow the number. The same patch makes the game read its detail distance from DETAIL_WORD; the distance the
// owner chose is in the patch as well, and is the most this file ever sets. Without the patch nothing is written.
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "libretro.h"

#define LOOP 0x277B88     // lw v0, counter(gp); lw v1, PACE_WORD; slt a0, v0, v1
#define PACE_WORD 0x4B9E60 // in 64 bytes of padding that the game neither reads nor writes
#define DISTANCE 0x248800  // lui v1, the chosen distance's upper half; lwc1 f1, DETAIL_WORD
#define DETAIL_WORD 0x4B9E64
#define DETAIL_LEAST 0.10 // below this whole buildings beside the road are missing
#define FIELD (1.0 / 59.94)

static int memory = -1;     // this process's memory: a write there cannot fault on a page the recompiler protects
static uint64_t ram;        // where the EE's RAM starts
static int fixed;           // RGDS_PS2_PACE=2|3: always this many vblanks
static double most;         // the chosen detail distance, 0 without that part of the patch
static double started;      // when the field began

static bool find_ram(void) {
    FILE *maps = fopen("/proc/self/maps", "r");
    if (!maps) return false;
    char line[512];
    ram = 0;
    while (!ram && fgets(line, sizeof line, maps)) {
        unsigned long long start, offset;
        if (strstr(line, "/pcsx2_") && sscanf(line, "%llx-%*x %*s %llx", &start, &offset) == 2 && offset == 0) ram = start;
    }
    fclose(maps);
    return ram != 0;
}

static bool patched(void) {
    static const uint32_t loop[3] = {0x8F82ED1C, 0x8F83E2F0, 0x0043202A};
    uint32_t now[3];
    return pread(memory, now, sizeof now, (off_t)(ram + LOOP)) == sizeof now && !memcmp(now, loop, sizeof loop);
}

static double clock_now(clockid_t clock) {
    struct timespec t;
    return clock_gettime(clock, &t) ? 0 : (double)t.tv_sec + t.tv_nsec * 1e-9;
}

static double chosen_distance(void) {
    uint32_t now[2], bits;
    float value;
    if (pread(memory, now, sizeof now, (off_t)(ram + DISTANCE)) != sizeof now || now[0] >> 16 != 0x3C03 ||
        now[1] != 0xC781E2F4)
        return 0;
    bits = now[0] << 16;
    memcpy(&value, &bits, sizeof value);
    return value >= DETAIL_LEAST && value <= 1 ? value : 0;
}

// The processor time of the thread that runs the game's main processor, or 0.
static double ee_time(void) {
    static clockid_t ee;
    static bool looked;
    if (!looked) {
        looked = true;
        DIR *tasks = opendir("/proc/self/task");
        for (struct dirent *e; tasks && (e = readdir(tasks));) {
            char path[64], name[32] = "";
            const int id = atoi(e->d_name);
            snprintf(path, sizeof path, "/proc/self/task/%d/comm", id);
            FILE *f = id ? fopen(path, "r") : NULL;
            if (!f) continue;
            if (fgets(name, sizeof name, f) && !strncmp(name, "CPU Thread", 10)) ee = (clockid_t)((~(unsigned)id << 3) | 6);
            fclose(f);
        }
        if (tasks) closedir(tasks);
    }
    return ee ? clock_now(ee) : 0;
}

// The detail distance for the next field. The core works a few fields ahead of the player, so a field that had to be
// waited for means the game fell behind: less detail at once, half of it within half a second. When none was waited for
// and the main processor has time over, it comes back, faster the more time is left.
static double detail(double now, double waited, bool thirty) {
    static double value, slow, ee_at, wall_at;
    static int calm;
    if (value <= 0) value = most;
    // One long field is the disc or new code being translated, and less detail would not have helped.
    slow += ((waited < 0.03 ? waited : 0.03) - slow) / 8;
    calm = slow < 0.002 && thirty ? calm + 1 : 0;
    if (slow > 0.005 || !thirty) value *= 0.977;
    if (calm % 20 == 0) {
        const double ee = ee_time(), busy = now > wall_at ? (ee - ee_at) / (now - wall_at) : 1;
        if (calm && ee > 0 && busy < 0.93) value *= 1 + (0.93 - busy);
        ee_at = ee;
        wall_at = now;
    }
    value = value > most ? most : value < DETAIL_LEAST ? DETAIL_LEAST : value;
    return value;
}

// Before every field.
void rgds_pace_start(void) { started = clock_now(CLOCK_MONOTONIC); }

// After every field. How far the game is behind the clock, in fields, decides the next picture's length: the player
// lets it catch up by as much as it fell behind (RGDS_PLAY_FRAME_LIMIT=2).
void rgds_pace(void) {
    static double last, behind;
    static unsigned long fields, fast, pictures_at;
    static double shown, least = 1;
    static const char *stats;
    static bool on;
    if (memory == -1) {
        memory = open("/proc/self/mem", O_RDWR | O_CLOEXEC);
        const char *want = getenv("RGDS_PS2_PACE");
        fixed = want ? atoi(want) : 0;
        stats = getenv("RGDS_ARM_THREAD_STATS");
        if (memory < 0) memory = -2;
    }
    if (memory < 0) return;
    if (fields++ % 60 == 0) {
        const bool was = on;
        on = (ram || find_ram()) && patched();
        most = on ? chosen_distance() : 0;
        if (on != was)
            fprintf(stderr, "ARMSX2 adapter: 30/20 pictures a second %s, detail up to %.2f\n", on ? "on" : "off", most);
    }
    const double now = clock_now(CLOCK_MONOTONIC), passed = now - last;
    last = now;
    if (stats && passed > 0.06 && passed < 5)
        fprintf(stderr, "armlate %lu: %.0f ms, %.0f of it in the core, at %.3f\n", fields, passed * 1e3, (now - started) * 1e3, now);
    if (!on) return;
    // A pause is not slowness. Old lag fades in about half a second: the player drops what it cannot make up, and then
    // keeps exact time, so lag that only added up would never go away and the game would stay at 20.
    // One long field counts for two: it is mostly the display or the disc, and the player makes up for it.
    const double lost = passed / FIELD - 1;
    behind = passed > 0.25 ? 0 : behind * 0.97 + (lost < 1 ? lost : 1);
    behind = behind < -0.5 ? -0.5 : behind > 4 ? 4 : behind;
    static float far = 0;
    // While there is detail left to take away, a short dip is better than a second of 20 pictures.
    const double late = most > 0 && far > DETAIL_LEAST * 1.01 ? 3 : 1;
    const uint32_t vblanks = fixed == 2 || fixed == 3 ? (uint32_t)fixed : behind >= late ? 3 : 2;
    if (most > 0) {
        far = (float)detail(now, passed > 0.25 ? 0 : now - started, behind < 1);
        if (pwrite(memory, &far, sizeof far, (off_t)(ram + DETAIL_WORD)) != sizeof far) on = false;
        shown += far;
        least = far < least ? far : least;
    }
    if (pwrite(memory, &vblanks, sizeof vblanks, (off_t)(ram + PACE_WORD)) != sizeof vblanks) on = false;
    fast += vblanks == 2;
    if (fields - pictures_at >= 60) {
        if (stats)
            fprintf(stderr, "armpace %lu %.0f%% at 30, detail %.2f, least %.2f\n", fields,
                    100.0 * (double)fast / (double)(fields - pictures_at), shown / (double)(fields - pictures_at), least);
        pictures_at = fields;
        fast = 0;
        shown = 0;
        least = 1;
    }
}

// Whether an uncompressed image is the US v4.00 disc: its boot file's name is in the root folder, near the start.
static bool vice_city(const char *path) {
    static char head[1 << 20];
    static const char name[] = "SLUS_205.52";
    const int f = path ? open(path, O_RDONLY | O_CLOEXEC) : -1;
    if (f < 0) return false;
    const ssize_t n = pread(f, head, sizeof head, 0);
    close(f);
    return n > 0 && memmem(head, (size_t)n, name, sizeof name - 1) != NULL;
}

// Vice City gains 4 to 7 points of speed when the EE may run further ahead of the IOP. Other games keep the core's
// default, which its lag rules were tested with. RGDS_PS2_TIGHT in the environment wins.
bool retro_load_game(const struct retro_game_info *game) {
    if (game && vice_city(game->path)) setenv("RGDS_PS2_TIGHT", "196608", 0);
    bool (*load)(const struct retro_game_info *) = (bool (*)(const struct retro_game_info *))dlsym(RTLD_NEXT, "retro_load_game");
    return load(game);
}

// The bench's ps2_armstate.c has its own, which calls rgds_pace() too.
__attribute__((weak)) void retro_run(void) {
    static void (*run)(void);
    if (!run) run = (void (*)(void))dlsym(RTLD_NEXT, "retro_run");
    rgds_pace_start();
    run();
    rgds_pace();
}
