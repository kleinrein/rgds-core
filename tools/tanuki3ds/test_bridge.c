// The game menu's side of the 3DS engine without SDL, GL or a game: messages go in through the control file, answers
// and side files come out beside it.
#include <assert.h>
#include <errno.h>
#include <execinfo.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64, Uint64;
typedef unsigned GLuint;
typedef int GLint;
#define SDL_NS_PER_MS 1000000ull
#define SDL_NS_PER_SECOND 1000000000ull

typedef struct {
    int unused;
} E3DS;

static struct {
    bool running, initialized, fastforward;
    char* romfilenoext;
    E3DS system;
} ctremu;

static Uint64 clock_ns = SDL_NS_PER_SECOND;

static Uint64 SDL_GetTicksNS(void) {
    return clock_ns;
}

// ---- the rest of the engine
static int worker_stops, scale, automatic;
static bool scale_works = true, audio_held, no_memory;

static bool gpu_worker_on(void) {
    return true;
}

static void gpu_worker_stop(void) {
    worker_stops++;
}

static void rgds_worker_restart(void) {}

static void rgds_audio_hold(bool hold) {
    audio_held = hold;
}

static void read_controls(void) {}

static bool set_frame(const char* frame) {
    return !strcmp(frame, "off");
}

static const char* rgds_shader_file(int id) {
    return id == 12 ? "lcd" : nullptr;
}

static int rgds_scale_quarters(const char* v) {
    return !strcmp(v, "1.5") ? 6 : !strcmp(v, "2") ? 8 : 0;
}

static bool rgds_change_scale(int quarters) {
    if (!quarters || !scale_works) {
        return false;
    }
    scale = quarters;
    return true;
}

static bool rgds_auto_scale(bool on) {
    if (on && !scale_works) {
        return false;
    }
    automatic = on;
    return true;
}

typedef struct SSLoaded SSLoaded;

enum {
    SS_REFUSED_NO,
    SS_REFUSED_CONTENT,
    SS_REFUSED_OTHER
};

static int refusal, saves, loads, finished;
static bool write_fails;

static void* savestate_capture(u64* size) {
    *size = 5;
    return no_memory ? nullptr : strdup("state");
}

static bool savestate_write(const char* path, const void* blob, u64 size) {
    saves++;
    FILE* f = fopen(path, "w");
    assert(f && fwrite(blob, 1, size, f) == size);
    fclose(f);
    return !write_fails;
}

static SSLoaded* savestate_read(const char* path, bool* wrecked) {
    loads++;
    *wrecked = false;
    return !refusal && !access(path, F_OK) ? (SSLoaded*)&loads : nullptr;
}

static void savestate_read_finish(SSLoaded* loaded) {
    finished += loaded != nullptr;
}

static int savestate_refusal(void) {
    return refusal;
}

static int cheat_on[2] = {0, -1}, cheats = 2, cheats_told;
static bool held;

static int cheats_count(void) {
    return cheats;
}

static int cheats_group_count(void) {
    return 1;
}

static bool cheats_held(void) {
    return held;
}

static bool cheats_group(int i, const char** name, int* exclusive) {
    *name = "Your\tcodes";
    *exclusive = 1;
    return i == 0;
}

static bool cheats_entry(int i, const char** name, const char** description, int* group, int* state) {
    *name = i ? "Broken" : "Coins\n99";
    *description = i ? "This code can't be used here." : nullptr;
    *group = i ? -1 : 0;
    *state = cheat_on[i];
    return true;
}

static bool cheats_set(E3DS* s, int i, bool on) {
    if (i != 0) {
        return false;
    }
    cheat_on[0] = on;
    return true;
}

static void cheats_state_loaded(E3DS* s) {
    cheats_told++;
}

typedef struct {
    char name[32];
    int ping_ms;
    bool me, host, live;
} WirelessPlayer;

static bool wireless_session(void) {
    return getenv("RGDS_CTR_WIRELESS") != nullptr;
}

static int wireless_linked(void) {
    return 61;
}

static int wireless_players(WirelessPlayer* out, int max) {
    assert(max >= 3);
    out[0] = (WirelessPlayer){"Ada", 0, true, true, true};
    out[1] = (WirelessPlayer){"Kim\t2", 6, false, false, true};
    out[2] = (WirelessPlayer){"Gone", 0, false, false, false};
    return 3;
}

// ---- what reaches the card
static int answers, synced;
static char last_renamed[600];
static u64 room = 1ull << 40;

static bool no_threads;

static int test_pthread_create(pthread_t* thread, const pthread_attr_t* how, void* (*run)(void*), void* arg) {
    return no_threads ? EAGAIN : pthread_create(thread, how, run, arg);
}

static int test_rename(const char* from, const char* to) {
    const char* dot = strrchr(to, '.');
    if (dot && !strcmp(dot, ".result")) {
        answers++;
    } else {
        snprintf(last_renamed, sizeof last_renamed, "%s", to);
    }
    return rename(from, to);
}

static int test_fsync(int fd) {
    struct stat st;
    assert(!fstat(fd, &st) && S_ISDIR(st.st_mode));
    assert(strstr(last_renamed, "auto.state")); // the folder after the rename, not before
    synced++;
    return 0;
}

static int test_statvfs(const char* path, struct statvfs* out) {
    struct stat st;
    assert(!stat(path, &st) && S_ISDIR(st.st_mode));
    char left[600];
    snprintf(left, sizeof left, "%s/auto.state.pending", path);
    assert(access(left, F_OK)); // what a cut save left takes no room from this one
    memset(out, 0, sizeof *out);
    out->f_frsize = 4096;
    out->f_bavail = room / 4096;
    return 0;
}

#define rename test_rename
#define pthread_create test_pthread_create
#define fsync test_fsync
#define statvfs(path, out) test_statvfs(path, out)
#include "state.h"
#include "bridge.h"

static char folder[256];

static const char* at(const char* name) {
    static char path[4][400];
    static int n;
    char* p = path[n++ % 4];
    snprintf(p, 400, "%s/%s", folder, name);
    return p;
}

static void put(const char* path, const char* text) {
    FILE* f = fopen(path, "w");
    assert(f);
    fputs(text, f);
    fclose(f);
}

static const char* get(const char* path) {
    static char text[2][4096];
    static int n;
    char* p = text[n++ % 2];
    memset(p, 0, 4096);
    FILE* f = fopen(path, "r");
    if (f) {
        fread(p, 1, 4095, f);
        fclose(f);
    }
    return p;
}

static bool tick(void) {
    clock_ns += 26 * SDL_NS_PER_MS;
    return rgds_bridge_tick();
}

static int token;

// Sends one message and says what came back: "" for none, and never more than one.
static const char* send(const char* what) {
    char line[200];
    snprintf(line, sizeof line, "t-%d %s\n", ++token, what);
    put(g.control, line);
    answers = 0;
    ctremu.running = true;
    unlink(g.result);
    atomic_store(&g.note, nullptr);
    tick();
    while (g.job) {
        usleep(200);
        tick();
    }
    for (int i = 0; i < 5; i++) {
        tick();
    }
    assert(answers <= 1);
    if (!answers) {
        return "";
    }
    static char state[64];
    int back = 0;
    assert(sscanf(get(g.result), "token=t-%d\nstate=%63s", &back, state) == 2 && back == token);
    return state;
}

#define EXPECT(what, answer)                                                                                           \
    do {                                                                                                               \
        const char* got = send(what);                                                                                  \
        if (strcmp(got, answer)) {                                                                                     \
            fprintf(stderr, "line %d: %s answered \"%s\", not \"%s\"\n", __LINE__, what, got, answer);                 \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)
#define NOTE(words) assert(atomic_load(&g.note) && !strcmp(atomic_load(&g.note), words))
#define NO_NOTE() assert(!atomic_load(&g.note))

int main(void) {
    snprintf(folder, sizeof folder, "%s/game", getenv("PWD"));
    mkdir(folder, 0777);
    unsetenv("RGDS_CTR_WIRELESS");
    setenv("RGDS_HUD_CHECKPOINT_SAVED", "Punkt lagret", 1);
    g.on = ctremu.initialized = g.autosave = true;
    snprintf(g.control, sizeof g.control, "%s", at("control"));
    snprintf(g.block, sizeof g.block, "%s", at("control.blocked"));
    snprintf(g.result, sizeof g.result, "%s", at("control.result"));
    snprintf(g.speed_state, sizeof g.speed_state, "%s", at("control.speed-state"));
    snprintf(g.speed_request, sizeof g.speed_request, "%s", at("control.speed-request"));
    snprintf(g.autostate, sizeof g.autostate, "%s", at("states/auto.state"));

    // no save point yet
    EXPECT("quick-load", "load-failed");
    NOTE("No checkpoint yet");
    EXPECT("load", "load-failed");
    NO_NOTE();

    // saving, and the folder after it
    EXPECT("save", "saved");
    assert(synced == 1 && !strcmp(get(g.autostate), "state") && ctremu.running);
    NO_NOTE();
    EXPECT("quick-save", "saved");
    NOTE("Punkt lagret");
    assert(synced == 2 && ctremu.running);
    EXPECT("save-quit", "saved");
    assert(!ctremu.running);
    EXPECT("quit", "saved");
    assert(!ctremu.running && saves == 4);

    // a save that fails keeps the old point and leaves nothing behind
    put(g.autostate, "old");
    write_fails = true;
    EXPECT("save-quit", "save-failed");
    assert(ctremu.running);
    EXPECT("quick-save", "save-failed");
    NOTE("Could not save");
    write_fails = false;
    no_memory = true;
    EXPECT("save", "save-failed");
    no_memory = false;
    int before = saves, stops = worker_stops;
    put(at("states/auto.state.pending"), "left by a power cut");
    room = 4096; // the last state is three bytes
    EXPECT("save", "saved");
    put(g.autostate, "old");
    truncate(g.autostate, 1 << 20);
    room = (1 << 20) + (1 << 19) - 4096;
    EXPECT("save", "save-failed");
    assert(saves == before + 1 && worker_stops == stops + 1); // refused before the game was held up
    room += 4096;
    EXPECT("save", "saved");
    unlink(g.autostate);
    room = (64 << 20) - 4096;
    EXPECT("save", "save-failed");
    room += 4096;
    EXPECT("save", "saved");
    assert(access(at("states/auto.state.pending"), F_OK));

    // no thread to be had, as when memory runs out: slower, but done and answered
    before = finished;
    no_threads = true;
    EXPECT("save", "saved");
    EXPECT("load", "loaded");
    EXPECT("save-quit", "saved");
    assert(!ctremu.running && !tick() && finished == before + 1);
    no_threads = false;

    // loading
    before = finished;
    EXPECT("load", "loaded");
    NO_NOTE();
    EXPECT("quick-load", "load-dispatched");
    NOTE("Checkpoint loaded");
    assert(finished == before + 2 && cheats_told == finished);
    refusal = SS_REFUSED_CONTENT;
    EXPECT("load", "load-content");
    EXPECT("quick-load", "load-content");
    NOTE("Made with other updates or mods");
    refusal = SS_REFUSED_OTHER;
    EXPECT("load", "load-failed");
    EXPECT("quick-load", "load-failed");
    NOTE("Could not load");
    refusal = SS_REFUSED_NO;
    assert(finished == before + 2 && !strcmp(get(g.autostate), "state"));

    // a point refused at the start is not lost to the first save after it, and only then goes aside
    clock_ns += 3 * SDL_NS_PER_SECOND;
    atomic_store(&g.note, nullptr);
    setenv("RGDS_NATIVE_AUTOLOAD", "1", 1);
    put(g.autostate, "made with a mod");
    refusal = SS_REFUSED_CONTENT;
    rgds_bridge_autoload();
    NOTE("Made with other updates or mods");
    refusal = SS_REFUSED_NO;
    write_fails = true;
    EXPECT("save", "save-failed");
    write_fails = false;
    assert(!strcmp(get(g.autostate), "made with a mod") && access(at("states/auto.state.content"), F_OK));
    EXPECT("save", "saved");
    assert(!strcmp(get(g.autostate), "state") && !strcmp(get(at("states/auto.state.content")), "made with a mod"));
    EXPECT("save", "saved");
    assert(!strcmp(get(at("states/auto.state.content")), "made with a mod"));
    unsetenv("RGDS_NATIVE_AUTOLOAD");
    EXPECT("quick-none", "quick-unavailable");
    NOTE("This game keeps no checkpoints");

    // leaving
    before = saves;
    EXPECT("quit-discard", "");
    assert(!ctremu.running && saves == before);
    g.autosave = false;
    EXPECT("quit", "");
    assert(!ctremu.running && saves == before);
    g.autosave = true;
    EXPECT("park", "park-unavailable");
    EXPECT("unpark", "unpark-failed");
    EXPECT("unpark:/tmp/a log", "unpark-failed");
    assert(ctremu.running);

    // speed, picture, cheats
    EXPECT("fast-forward", "fast-forward-on");
    EXPECT("fast-forward", "fast-forward-off");
    EXPECT("play-scale:1.5", "play-graphics-applied");
    assert(scale == 6 && !automatic);
    EXPECT("play-scale:auto", "play-graphics-applied");
    assert(automatic);
    EXPECT("play-scale:9", "play-graphics-failed");
    assert(automatic);
    EXPECT("play-scale:2", "play-graphics-applied");
    assert(scale == 8 && !automatic);
    scale_works = false;
    EXPECT("play-scale:auto", "play-graphics-failed");
    assert(!automatic);
    EXPECT("shader:12", "shader-applied");
    EXPECT("shader:13", "shader-failed");
    EXPECT("fps:1", "fps-on");
    EXPECT("fps:0", "fps-off");
    held = true;
    rgds_bridge_cheats();
    assert(!strcmp(get(at("control.cheats")),
                   "count=2\ngroups=1\nheld=1\ngroup_0=Your codes\ngroup_0_exclusive=1\n"
                   "cheat_0=Coins 99\ncheat_0_description=\ncheat_0_group=0\ncheat_0_state=0\n"
                   "cheat_1=Broken\ncheat_1_description=This code can't be used here.\n"
                   "cheat_1_group=-1\ncheat_1_state=-1\n"));
    held = false;
    EXPECT("cheat:0:1", "cheat-on");
    assert(strstr(get(at("control.cheats")), "cheat_0_state=1\n") && !strstr(get(at("control.cheats")), "held"));
    EXPECT("cheat:0:0", "cheat-off");
    assert(strstr(get(at("control.cheats")), "cheat_0_state=0\n"));
    for (const char** bad = (const char*[]){"cheat:1:1", "cheat:0:2", "cheat:0:10", "cheat:0", "cheat:x:1", nullptr};
         *bad; bad++) {
        EXPECT(*bad, "cheat-failed");
    }
    cheats = 0;
    rgds_bridge_cheats();
    assert(!strcmp(get(at("control.cheats")), "count=0\ngroups=0\n"));

    // nothing this engine knows
    for (const char** odd = (const char*[]){"rewind-list", "quick-fps:1", "saved", "quit-now", "parking", nullptr};
         *odd; odd++) {
        EXPECT(*odd, "unknown");
    }
    assert(ctremu.running);

    // the menu outside a session: once, as it opens
    put(g.block, "");
    assert(tick() && audio_held && !strcmp(get(at("control.net")), "live=0\n"));
    unlink(at("control.net"));
    for (int i = 0; i < 100; i++) {
        assert(tick());
    }
    assert(access(at("control.net"), F_OK));
    unlink(g.block);
    assert(!tick() && !audio_held);

    // a session: no points, one speed, out by every way the supervisor has
    setenv("RGDS_CTR_WIRELESS", "CTR00030700", 1);
    before = saves;
    stops = loads;
    for (const char** a = (const char*[]){"save", "save-quit", "load", "quick-save", "quick-load", nullptr}; *a; a++) {
        EXPECT(*a, "save-net");
    }
    NOTE("Could not save");
    assert(ctremu.running);
    EXPECT("fast-forward", "fast-forward-unavailable");
    put(g.speed_request, "token=s-1\naction=fast-forward-on\n");
    for (int i = 0; i < 5; i++) {
        tick();
    }
    assert(!ctremu.fastforward);
    EXPECT("park", "park-unavailable");
    assert(ctremu.running);
    EXPECT("quit-discard", "");
    assert(!ctremu.running);
    EXPECT("quit", "");
    assert(!ctremu.running && saves == before && loads == stops);

    // who is in it: as the menu opens and every second while it is up, not while playing
    unlink(at("control.net"));
    for (int i = 0; i < 100; i++) {
        tick();
    }
    assert(access(at("control.net"), F_OK));
    put(g.block, "");
    assert(tick());
    assert(!strcmp(get(at("control.net")), "live=1\nlinked=61\nrole=host\nplayer=Ada\t0\t1\nplayer=Kim 2\t6\t0\n"));
    int written = 0;
    for (int i = 0; i < 200; i++) { // 5.2 s
        unlink(at("control.net"));
        tick();
        written += !access(at("control.net"), F_OK);
    }
    assert(written == 5);
    unlink(g.block);
    unsetenv("RGDS_CTR_WIRELESS");
    tick();
    put(g.speed_request, "token=s-2\naction=fast-forward-on\n");
    for (int i = 0; i < 5; i++) {
        tick();
    }
    assert(ctremu.fastforward); // a speed request outside one still works
    printf("bridge ok\n");
}
