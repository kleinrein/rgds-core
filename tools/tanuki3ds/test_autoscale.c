// A handheld in miniature: a scene costs the GPU and the CPU so much, the resolution decides how many of the pictures
// come out, and the engine's rgds_autoscale.c decides the resolution.
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "rgds_autoscale.h"

static struct {
    AutoScale state;
    AutoSample next;
    float gpu;  // load at 1x, 1 = all of it; above that pictures are lost
    float cpu;  // share of the pictures the CPU loses whatever the resolution
    bool deaf;  // no load signal
    bool stuck; // a change never happens (log only)
    int changes, ups, pictures;
    u64 changed_at;
} t;

static void start(int quarters, int ceiling) {
    memset(&t, 0, sizeof t);
    t.pictures = 30;
    t.next = (AutoSample){.quarters = quarters, .frames = 30, .room = true, .now_ms = 1000};
    autoscale_init(&t.state, quarters, ceiling, 1000);
}

static int window(void) {
    AutoSample* s = &t.next;
    float want = t.gpu * s->quarters * s->quarters / 16;
    s->now_ms += 500;
    s->transfers = s->frames ? t.pictures : 0;
    s->gpu_load = t.deaf ? -1 : fminf(want, 1);
    float kept = fminf(want > 1 ? 1 / want : 1, 1 - t.cpu);
    s->lost = lroundf(s->transfers * (1 - kept));
    int q = autoscale_step(&t.state, s);
    if (!q) {
        return 0;
    }
    assert(q != s->quarters && q >= 4 && q <= t.state.ceiling);
    assert(!t.changes || s->now_ms - t.changed_at >= 10000);
    assert(q < s->quarters || ((s->quiet || t.state.eager) && s->room));
    assert(!t.deaf && !s->fast_forward && !s->busy);
    t.changes++;
    t.ups += q > s->quarters;
    t.changed_at = s->now_ms;
    if (!t.stuck) {
        s->quarters = q;
    }
    return q;
}

static int seconds(int n) {
    int before = t.changes;
    for (int i = 0; i < n * 2; i++) {
        window();
    }
    return t.changes - before;
}

// The menu over the game: no frames, and its own light load.
static int menu(int n) {
    float gpu = t.gpu;
    t.next.quiet = true;
    t.next.frames = 0;
    t.gpu = 0.01f;
    int changes = seconds(n);
    t.next.quiet = false;
    t.next.frames = 30;
    t.gpu = gpu;
    return changes;
}

static void keeps_what_works(void) {
    start(8, 8);
    t.gpu = 0.15f; // 0.6 at 2x
    assert(seconds(1200) == 0 && menu(60) == 0 && autoscale_settled(&t.state) == 8);
}

static void gpu_bound(void) {
    start(8, 8);
    t.gpu = 0.4f;            // 1.6 at 2x, 0.9 at 1.5x
    assert(seconds(5) == 0); // the first seconds never count
    assert(seconds(5) == 1 && t.next.quarters == 6);
    assert(seconds(1200) == 0 && menu(5) == 0); // it helped, and 0.9 leaves no room to go back
    assert(autoscale_settled(&t.state) == 6);

    // down to the floor, and never through it
    start(8, 8);
    t.gpu = 0.6f; // 2.4, then 1.35, then 0.6
    assert(seconds(1200) == 2 && t.next.quarters == 4 && autoscale_settled(&t.state) == 4);

    // from an odd resolution to the ladder's next one
    start(9, 10);
    t.gpu = 0.4f;
    seconds(20);
    assert(t.next.quarters == 6 || t.next.quarters == 8);
}

static void three_windows_are_not_enough(void) {
    start(8, 8);
    for (int i = 0; i < 300; i++) {
        t.gpu = i % 6 < 3 ? 0.28f : 0.1f; // one in ten lost
        assert(!window());
    }
    // one in three lost: a single window is a hitch, two in a row are not
    start(8, 8);
    for (int i = 0; i < 300; i++) {
        t.gpu = i % 2 ? 0.4f : 0.1f;
        assert(!window());
    }
    t.gpu = 0.1f;
    assert(!window());
    t.gpu = 0.4f;
    assert(!window() && window() == 6);
    // three in a hundred lost is a bad moment, not a reason
    start(8, 8);
    t.pictures = 100;
    t.gpu = 0.25f / 0.97f;
    assert(seconds(300) == 0);
}

static void cpu_bound(void) {
    // the GPU has room: the resolution is not to blame
    start(8, 8);
    t.gpu = 0.2f;
    t.cpu = 0.3f;
    assert(seconds(600) == 0 && menu(10) == 0);

    // both are busy: one try, which does not help, back unseen, then five minutes of peace
    start(8, 8);
    t.gpu = 0.26f;
    t.cpu = 0.3f;
    assert(seconds(15) == 1 && t.next.quarters == 6);
    assert(seconds(60) == 0); // not before it can be done unseen
    assert(autoscale_settled(&t.state) == 8);
    assert(menu(2) == 1 && t.next.quarters == 8);
    assert(seconds(290) == 0);
    assert(seconds(20) == 1 && t.next.quarters == 6);

    // the menu opens straight after the step: still ten seconds apart
    start(8, 8);
    t.gpu = 0.26f;
    t.cpu = 0.3f;
    while (!window()) {}
    seconds(4);
    assert(menu(5) == 0 && menu(5) == 1);
}

static void scene_change(void) {
    start(8, 8);
    t.gpu = 0.4f;
    seconds(20);
    assert(t.next.quarters == 6);
    t.gpu = 0.12f;             // a light scene: 0.48 at 2x
    assert(seconds(300) == 0); // not while it would be seen
    assert(menu(1) == 1 && t.next.quarters == 8 && t.ups == 1);

    // the menu alone is no proof that the game has become lighter
    start(6, 8);
    t.gpu = 0.12f;
    seconds(25);
    assert(menu(300) == 0);
    seconds(10);
    assert(menu(1) == 1);

    // one step at a time, each after twice the wait, and never over the ceiling
    start(4, 8);
    t.gpu = 0.05f;
    seconds(35);
    assert(menu(1) == 1 && t.next.quarters == 6);
    seconds(50);
    assert(menu(1) == 0);
    seconds(15);
    assert(menu(1) == 1 && t.next.quarters == 8);
    seconds(1300);
    assert(menu(30) == 0);

    // from 2x to 3x, where 0.7 is still room enough, one step at a time
    start(8, 12);
    t.gpu = 0.7f / 9;
    seconds(35);
    assert(menu(1) == 1 && t.next.quarters == 10);
    seconds(65);
    assert(menu(1) == 1 && t.next.quarters == 12);
    seconds(1300);
    assert(menu(30) == 0);

    // 0.8 at 2x would be too close
    start(6, 8);
    t.gpu = 0.8f / 4;
    seconds(600);
    assert(menu(30) == 0);

    // hardly any loss still counts as none
    start(6, 8);
    t.pictures = 200;
    t.gpu = 0.1f;
    t.cpu = 0.0101f; // 2 in 200: 1 %
    seconds(60);
    assert(menu(1) == 0);
    t.cpu = 0.005f;
    seconds(60);
    assert(menu(1) == 1);
}

static void first_run(void) {
    // straight to 3x while playing, if the game is light enough
    start(8, 12);
    t.state.eager = true;
    t.gpu = 0.7f / 9;
    assert(seconds(40) == 2 && t.next.quarters == 12);
    // the first step down ends that: from there only when it is not seen
    t.gpu = 1.3f / 9;
    assert(seconds(20) == 1 && t.next.quarters == 10 && !t.state.eager);
    t.gpu = 0.05f;
    assert(seconds(120) == 0);
    // too heavy from the start, or no memory
    start(8, 12);
    t.state.eager = true;
    t.gpu = 0.6f / 4;
    assert(seconds(120) == 0);
    start(8, 12);
    t.state.eager = true;
    t.next.room = false;
    t.gpu = 0.05f;
    assert(seconds(120) == 0);
}

static void far_too_heavy(void) {
    // one step cannot take a third of the loss away: on down to what the game can do, and never back up
    static const struct {
        float gpu;
        int ends;
    } games[] = {{0.25f, 8}, {0.3f, 6}, {0.5f, 4}, {0.75f, 4}, {3, 4}};

    for (int i = 0; i < countof(games); i++) {
        start(12, 12);
        t.gpu = games[i].gpu;
        for (int m = 0; m < 20; m++) {
            seconds(60);
            menu(3);
        }
        assert(t.next.quarters == games[i].ends && !t.ups);
        assert(autoscale_learned(&t.state, 12) == games[i].ends);
    }
    // the CPU loses pictures too: down only as far as that helps
    start(12, 12);
    t.gpu = 0.2f;
    t.cpu = 0.3f;
    seconds(60);
    assert(menu(3) == 1 && t.next.quarters == 10);
}

static void remembered(void) {
    // a short run, one without a signal: nothing is written, and the next is still the first
    start(8, 12);
    seconds(50);
    assert(!autoscale_learned(&t.state, 0));
    seconds(20);
    assert(autoscale_learned(&t.state, 0) == 8);
    start(8, 12);
    t.deaf = true;
    seconds(600);
    assert(!autoscale_learned(&t.state, 12));
    // battery saver holds it at 1.5x: that says nothing, unless the game cannot do even that, or could not before
    start(6, 6);
    seconds(100);
    assert(!autoscale_learned(&t.state, 12) && !autoscale_learned(&t.state, 0));
    assert(autoscale_learned(&t.state, 4) == 6);
    t.gpu = 0.7f;
    seconds(20);
    assert(autoscale_learned(&t.state, 12) == 4);
}

static void light_and_heavy(void) {
    // 2.5 minutes of each, the menu now and then: whatever the hour, a heavy scene is not left losing pictures
    start(8, 8);
    for (int i = 0; i < 40; i++) {
        t.gpu = i % 2 ? 0.4f : 0.1f;
        for (int m = 0; m < 3; m++) {
            seconds(50);
            menu(3);
        }
        if (i % 2) {
            assert(t.next.quarters == 6);
        }
    }
    assert(t.ups == 3); // it gave up on 2x
}

static void flapping(void) {
    // a menu opened every 20 s between a light and a heavy scene: ever rarer, and three steps up at most
    start(8, 8);
    u64 up_at[8] = {};
    for (int i = 0; i < 3 * 60 * 6; i++) {
        t.gpu = i / 6 % 2 ? 0.12f : 0.4f;
        seconds(20);
        int ups = t.ups;
        menu(2);
        if (t.ups > ups) {
            up_at[ups] = t.next.now_ms;
        }
    }
    assert(t.ups && t.ups <= 3 && t.changes - t.ups <= 4); // the first step down, and each step up taken back
    for (int i = 2; i < t.ups; i++) {
        assert(up_at[i] - up_at[i - 1] >= up_at[i - 1] - up_at[i - 2]);
    }
}

static void frozen(void) {
    for (int kind = 0; kind < 3; kind++) {
        start(8, 8);
        t.gpu = 0.4f;
        t.deaf = kind == 0;
        t.next.fast_forward = kind == 1;
        t.next.busy = kind == 2;
        t.next.quiet = true;
        assert(seconds(1200) == 0 && t.next.quarters == 8);
    }
    // a signal that goes away in the middle of a trial
    start(8, 8);
    t.gpu = 0.26f;
    t.cpu = 0.3f;
    seconds(20);
    t.deaf = true;
    assert(menu(600) == 0);
}

static void log_only(void) {
    start(8, 8);
    t.gpu = 0.4f;
    t.stuck = true;
    assert(seconds(600) == 2 && autoscale_settled(&t.state) == 8); // refused: not again for five minutes
}

static void signal(void) {
    static const char* const text =
        "pos:\t0\nflags:\t02400002\ndrm-driver:\tpanfrost\ndrm-client-id:\t%d\n"
        "drm-engine-fragment:\t%llu ns\ndrm-cycles-fragment:\t%llu\ndrm-maxfreq-fragment:\t800000000 Hz\n"
        "drm-curfreq-fragment:\t400000000 Hz\ndrm-engine-vertex-tiler:\t%llu ns\ndrm-cycles-vertex-tiler:\t%llu\n"
        "drm-maxfreq-vertex-tiler:\t800000000 Hz\ndrm-total-memory:\t0\n";
    char one[1024], two[1024];
    GpuUse a = {}, b = {}, none = {};
    snprintf(one, sizeof one, text, 7, 1000000000ull, 400000000ull, 100000000ull, 40000000ull);
    snprintf(two, sizeof two, text, 9, 0ull, 0ull, 0ull, 0ull);
    assert(autoscale_fdinfo(&a, one) && !autoscale_fdinfo(&a, one) && autoscale_fdinfo(&a, two));
    // half a second later: 450 ms of pixels at half the clock
    snprintf(one, sizeof one, text, 7, 1450000000ull, 580000000ull, 200000000ull, 80000000ull);
    assert(autoscale_fdinfo(&b, one) && autoscale_fdinfo(&b, two));
    assert(fabsf(autoscale_load(&a, &b, 0.5, true) - 0.9f) < 0.001f);
    assert(fabsf(autoscale_load(&a, &b, 0.5, false) - 0.45f) < 0.001f);
    // the driver without its counters, another device, and nothing at all
    assert(!autoscale_fdinfo(&none, "drm-driver:\tpanfrost\ndrm-client-id:\t7\ndrm-maxfreq-fragment:\t800000000 Hz\n"));
    assert(!autoscale_fdinfo(&none, "pos:\t0\nflags:\t0100002\n"));
    assert(autoscale_load(&none, &none, 0.5, true) < 0 && autoscale_load(&none, &a, 0.5, true) < 0);
    GpuUse still = {};
    autoscale_fdinfo(&still, two);
    assert(autoscale_load(&still, &still, 0.5, true) < 0);
}

int main(void) {
    keeps_what_works();
    gpu_bound();
    three_windows_are_not_enough();
    cpu_bound();
    scene_change();
    first_run();
    far_too_heavy();
    remembered();
    light_and_heavy();
    flapping();
    frozen();
    log_only();
    signal();
    printf("autoscale ok\n");
}
