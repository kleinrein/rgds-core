#include <assert.h>
#include <stdbool.h>
#include "rgds_controls.h"

// A touch device on each bus. Opening a panel yields one contact.
enum { ABS_X, ABS_Y, EV_KEY, EV_ABS, BTN_TOUCH, O_RDONLY, O_NONBLOCK,
       SCREEN_WIDTH_BOT = 320, SCREEN_HEIGHT = 240 };
struct input_absinfo { int minimum, maximum; };
struct input_event { int type, code, value; };
static bool upper, pending;
static int closed = -1, px, py;
static bool rgds_touch_upper(void) { return upper; }
static char* realpath(const char* name, char* resolved) {
    strcpy(resolved, strstr(name, "event0/") ? "fe5e0000.i2c" : "fe5c0000.i2c");
    return resolved;
}
static int open(const char* name, int flags) {
    pending = true;
    return strstr(name, "event0") ? 10 : 11;
}
static void close(int fd) { closed = fd; }
#define EVIOCGABS(a) (a)
static void ioctl(int fd, int axis, struct input_absinfo* info) {
    *info = (struct input_absinfo){0, axis == ABS_X ? 639 : 479};
}
static int read(int fd, struct input_event* e, size_t size) {
    assert(fd == (upper ? 11 : 10));
    static int stage;
    if (!pending) return 0;
    if (stage == 0) *e = (struct input_event){EV_ABS, ABS_X, px};
    if (stage == 1) *e = (struct input_event){EV_ABS, ABS_Y, py};
    if (stage == 2) *e = (struct input_event){EV_KEY, BTN_TOUCH, 1};
    if (++stage == 3) { stage = 0; pending = false; }
    return sizeof *e;
}
#include "touch.h"

int main(void) {
    CtrProfile p;
    ctr_read(&p, NULL);
    for (unsigned i = 0; i < 14; ++i)
        assert(ctr_input(&p, 1u << i, 0,0,0,0).keys == 1u << i);
    FILE* f = fopen("ctr.ini", "w");
    assert(f);
    fputs("key0=1\nkey12=14\nkey13=15\nkey6=16\nkey7=17\ngain=150\ninvert=2\n"
          "dead=25\nposition=3\nborder=1\nred=17\ngreen=68\nblue=136\n"
          "key14=5\nkey9=99\ngain=0\nblue=999\ndead=abc\n", f);
    fclose(f);
    ctr_read(&p, "ctr.ini");
    assert(p.rgb == 0x114488 && p.position == 3 && p.border == 1 && p.map[9] == 9);
    CtrInput r = ctr_input(&p, 1, .19f, 1, .5f, 1);
    assert(r.keys == 2 && !r.x && r.y == 32767 && r.rx == 24575 && r.ry == -32767);
    r = ctr_input(&p, (1<<12) | (1<<13) | 5, 1, .5f, 0, 0);
    assert(!r.keys && r.tilt && r.tilt_x == 1 && r.tilt_y < -.74f && !r.x && !r.y);
    assert(r.rx == 32767 && r.ry == -32767);
    r = ctr_input(&p, (1<<6) | (1<<7), 0,0,0,0);
    assert(r.swap && !r.keys && !r.tilt);
    p.dpad = 1;
    r = ctr_input(&p, 1<<10, 0,0,0,0);
    assert(!r.keys && r.rx == -32767);
    int x, y;
    assert(spike_touch(&x,&y) && !x && !y);
    upper = true; px = 639; py = 479;
    assert(spike_touch(&x,&y) && closed == 10 && x == 319 && y == 239);
    upper = false; px = 320; py = 240;
    assert(spike_touch(&x,&y) && closed == 11 && x == 159 && y == 119);
    puts("Controls and panel routing passed");
}
