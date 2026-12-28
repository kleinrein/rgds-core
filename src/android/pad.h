// pad.h: the lower screen under an Android game. The game is above; here is a quiet surface of the same shape, where a
// finger lands at the same place in the game, every finger at once. A faint ghost of the picture to aim by (view.c
// lays it in the VIEW box) fades while the game is played and comes back when the fingers rest. The middle button turns
// the surface into Flash's touch pad, for what wants a pointer (the feel is play/src/companion/keyboard.cpp's: same
// filter, gain and timings): slide moves it, a tap taps there, press and keep still (or tap, then slide) holds the
// finger down.
#pragma once
#include <linux/input.h>
#include <linux/uinput.h>
#include <math.h>
#include <sys/ioctl.h>
#include "screens.h"

enum {
    SLOTS = 5 // fingers; the buttons' own come after them (buttons.h)
};

enum {
    TAP_TICKS = 18,
    AGAIN_TICKS = 15,
    HOLD_TICKS = 4,
    PRESS_TICKS = 30,
    CHARGE_FROM = 8,
    TRAIL = 17
};

#define TAP_TRAVEL PX(13.0) // its 8 and 12 layout pixels of 640
#define PRESS_TRAVEL PX(19.0)
#define SLACK PX(1.2)
#define GHOST .3f // the resting picture: enough to aim by, too little to watch
#define GHOST_EDIT .5f

struct euro {
    double x, dx, raw;
};

static double euro_alpha(double cutoff) {
    return 1 / (1 + 60 / (2 * M_PI * cutoff));
}

static double euro_step(struct euro* e, double v) {
    e->dx += euro_alpha(8) * ((v - e->raw) * 60 - e->dx);
    e->raw = v;
    e->x += euro_alpha(8 + .06 * fabs(e->dx)) * (v - e->x);
    return e->x;
}

struct finger {
    int down, x, y, key; // key: the button it landed on, or -1
};

struct pad {
    int touch, above, out; // the lower and the upper (RG DS) touch screens, and the one made for Android
    int slot, direct, leave, moved, buttons; // buttons: their key was touched
    int down_slots;                          // Android's fingers that are down
    struct finger now[SLOTS], was[SLOTS];
    struct finger up[SLOTS]; // on the upper screen: in the game itself
    int up_slot;
    int range[2][2]; // what each screen counts to, across and down
    int lead;        // the pad's finger, or -1
    struct euro fx, fy;
    double held_x, held_y, aim_x, aim_y, speed, x0, y0, last_x, last_y, travel, sent_x, sent_y;
    int tick, down_at, tapped_at, click, slid, dragging, out_down;
    double px, py;  // the pointer
    int seen_at;    // when it last moved
    int touched_at; // when a finger was last on the surface
    float ghost;    // how much of the picture shows, 0 to 1

    struct {
        float x, y;
        int at;
    } trail[TRAIL];

    int trails, ripple_at, ripple_kind;
    float ripple_x, ripple_y;
};

static void put(int fd, int type, int code, int value) {
    struct input_event e = {.type = type, .code = code, .value = value};
    if (write(fd, &e, sizeof(e)) < 0) {
        return;
    }
}

static int pad_open(struct pad* p, const char* device, const char* above) {
    memset(p, 0, sizeof(*p));
    p->direct = 1, p->lead = -1, p->px = W / 2, p->py = H / 2, p->tapped_at = -1000, p->ripple_at = -1000,
    p->touched_at = -1000, p->ghost = GHOST;
    p->touch = open(device, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    p->above = *above ? open(above, O_RDONLY | O_NONBLOCK | O_CLOEXEC) : -1;
    if (p->above >= 0) {
        ioctl(p->above, EVIOCGRAB, 1);
    }
    for (int i = 0; i < 4; ++i) {
        struct input_absinfo a = {.maximum = 0};
        ioctl(i / 2 ? p->above : p->touch, EVIOCGABS(i % 2 ? ABS_MT_POSITION_Y : ABS_MT_POSITION_X), &a);
        p->range[i / 2][i % 2] = a.maximum;
    }
    p->out = open("/dev/uinput", O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (p->touch < 0 || p->out < 0 || ioctl(p->touch, EVIOCGRAB, 1)) {
        return -1;
    }
    ioctl(p->out, UI_SET_EVBIT, EV_ABS);
    ioctl(p->out, UI_SET_EVBIT, EV_KEY);
    ioctl(p->out, UI_SET_KEYBIT, BTN_TOUCH);
    ioctl(p->out, UI_SET_KEYBIT, KEY_BACK);
    ioctl(p->out, UI_SET_PROPBIT, INPUT_PROP_DIRECT);
    const int axes[][2] = {{ABS_MT_SLOT, 2 * SLOTS + SPOTS - 1},
                           {ABS_MT_TRACKING_ID, 65535},
                           {ABS_MT_POSITION_X, W - 1},
                           {ABS_MT_POSITION_Y, H - 1},
                           {ABS_X, W - 1},
                           {ABS_Y, H - 1}};
    for (unsigned i = 0; i < sizeof(axes) / sizeof(*axes); ++i) {
        struct uinput_abs_setup a = {.code = axes[i][0], .absinfo = {.maximum = axes[i][1]}};
        if (ioctl(p->out, UI_ABS_SETUP, &a)) {
            return -1;
        }
    }
    struct uinput_setup setup = {.id = {.bustype = BUS_VIRTUAL, .vendor = 1, .product = 1}, .name = "RG DS touch"};
    return ioctl(p->out, UI_DEV_SETUP, &setup) || ioctl(p->out, UI_DEV_CREATE) ? -1 : 0;
}

// One finger of Android's: slot, down, where
static void tell(struct pad* p, int slot, int before, int down, double x, double y) {
    static int id;
    if (!before && !down) {
        return;
    }
    put(p->out, EV_ABS, ABS_MT_SLOT, slot);
    p->down_slots = down ? p->down_slots | 1 << slot : p->down_slots & ~(1 << slot);
    if (!before) {
        put(p->out, EV_ABS, ABS_MT_TRACKING_ID, id = (id + 1) % 65535);
    }
    if (down) {
        put(p->out, EV_ABS, ABS_MT_POSITION_X, fmin(fmax(x, 0), W - 1));
        put(p->out, EV_ABS, ABS_MT_POSITION_Y, fmin(fmax(y, 0), H - 1));
    } else {
        put(p->out, EV_ABS, ABS_MT_TRACKING_ID, -1);
    }
}

static void tell_end(struct pad* p) {
    put(p->out, EV_KEY, BTN_TOUCH, p->down_slots != 0);
    put(p->out, EV_SYN, SYN_REPORT, 0);
}

static int key_at(int x, int y) {
    if (y < H - ROW - EDGE / 2) {
        return -1;
    }
    int k = x * KEYS / W;
    return k < 0 ? 0 : k >= KEYS ? KEYS - 1 : k;
}

static double gain(double speed) { // speed in the layout's pixels, 640 wide
    speed *= 640. / W;
    return speed <= 80 ? 1 : 1 + 2.4 * (1 - exp(-(speed - 80) / 700));
}

static void move_by(struct pad* p, double dx, double dy) {
    double x = fmin(fmax(p->px + dx, 0), W - 1), y = fmin(fmax(p->py + dy, 0), H - 1);
    p->sent_x += x - p->px, p->sent_y += y - p->py;
    p->px = x, p->py = y;
    p->seen_at = p->tick;
}

static void ripple(struct pad* p, double x, double y, int kind) {
    p->ripple_x = x, p->ripple_y = y, p->ripple_at = p->tick, p->ripple_kind = kind;
}

static void all_up(struct pad* p) {
    for (int i = 0; i < SLOTS; ++i) {
        if (p->was[i].down && p->was[i].key < 0) {
            tell(p, i, 1, 0, 0, 0);
        }
    }
    if (p->out_down) {
        tell(p, 0, 1, 0, 0, 0);
    }
    p->out_down = p->dragging = p->click = 0, p->lead = -1;
    tell_end(p);
}

// A finger's place in the game, from its place on the copy
static double view_x(double x) {
    return fmin(fmax((x - VIEW_X) * W / VIEW_W, 0), W - 1);
}

static double view_y(double y) {
    return fmin(fmax((y - VIEW_Y) * H / VIEW_H, 0), H - 1);
}

static void changed(struct pad* p) { // a whole report of the touch screen
    for (int i = 0; i < SLOTS; ++i) {
        struct finger *n = &p->now[i], *w = &p->was[i];
        if (n->down && !w->down) {
            n->key = key_at(n->x, n->y);
        }
        if (!n->down && w->down && w->key >= 0 && key_at(n->x, n->y) == w->key) {
            if (w->key == KEY_GO_BACK) {
                put(p->out, EV_KEY, KEY_BACK, 1), put(p->out, EV_SYN, SYN_REPORT, 0);
                put(p->out, EV_KEY, KEY_BACK, 0), put(p->out, EV_SYN, SYN_REPORT, 0);
            } else if (w->key == KEY_LEAVE) {
                p->leave = 1;
            } else if (w->key == KEY_BUTTONS) {
                all_up(p);
                p->buttons = 1;
            } else {
                all_up(p);
                p->direct = !p->direct;
                for (int k = 0; k < SLOTS; ++k) {
                    p->now[k].key = p->now[k].down ? KEY_DIRECT : -1;
                }
            }
        }
        if (n->key < 0 && p->direct) {
            tell(p, i, w->down, n->down, view_x(n->x), view_y(n->y));
        } else if (n->key < 0 && n->down && !w->down && p->lead < 0) {
            p->lead = i, p->down_at = p->tick, p->travel = p->slid = 0;
            p->x0 = p->last_x = p->held_x = p->aim_x = n->x, p->y0 = p->last_y = p->held_y = p->aim_y = n->y;
            p->fx = (struct euro){n->x, 0, n->x}, p->fy = (struct euro){n->y, 0, n->y};
            p->speed = p->sent_x = p->sent_y = p->trails = 0;
            p->dragging = p->tick - p->tapped_at <= AGAIN_TICKS, p->tapped_at = -1000;
        } else if (i == p->lead) {
            if (n->down) {
                p->travel += fabs(n->x - p->last_x) + fabs(n->y - p->last_y);
                p->last_x = n->x, p->last_y = n->y;
                if (fabs(n->x - p->x0) + fabs(n->y - p->y0) > PRESS_TRAVEL) {
                    p->slid = 1;
                }
            } else { // where it lifts is not followed: a finger rolls off the glass
                const double g = gain(p->speed);
                move_by(p, (p->last_x - p->aim_x) * g, (p->last_y - p->aim_y) * g);
                if (p->travel <= TAP_TRAVEL && !p->dragging && p->tick - p->down_at <= TAP_TICKS) {
                    move_by(p, -p->sent_x, -p->sent_y); // exactly where it was when the finger landed
                    p->click = HOLD_TICKS, p->tapped_at = p->tick;
                    ripple(p, p->last_x, p->last_y, 1);
                }
                p->dragging = 0, p->lead = -1;
            }
        }
        *w = *n;
    }
    if (p->direct) {
        tell_end(p);
    }
    p->moved = 1;
}

// A touch screen's own count into the panel's pixels
static int place(const struct pad* p, int screen, int down, int value) {
    const int size = down ? H : W, range = p->range[screen][down];
    return range > 0 && range != size - 1 && range != size ? value * size / (range + 1) : value;
}

static void pad_events(struct pad* p, int act) { // act: 0 only notes where the fingers are
    struct input_event e[32];
    ssize_t n;
    while ((n = read(p->touch, e, sizeof(e))) > 0) {
        for (unsigned i = 0; i < n / sizeof(*e); ++i) {
            struct finger* f = p->slot >= 0 && p->slot < SLOTS ? &p->now[p->slot] : NULL;
            if (e[i].type == EV_SYN && e[i].code == SYN_REPORT) {
                if (act) {
                    changed(p);
                }
            } else if (e[i].type != EV_ABS) {
                continue;
            } else if (e[i].code == ABS_MT_SLOT) {
                p->slot = e[i].value;
            } else if (f && e[i].code == ABS_MT_TRACKING_ID) {
                f->down = e[i].value >= 0;
            } else if (f && e[i].code == ABS_MT_POSITION_X) {
                f->x = place(p, 0, 0, e[i].value);
            } else if (f && e[i].code == ABS_MT_POSITION_Y) {
                f->y = place(p, 0, 1, e[i].value);
            }
        }
    }
}

// The upper screen (the RG DS has one): fingers go to the game as they are
static void pad_above(struct pad* p, int act) {
    struct input_event e[32];
    ssize_t n;
    while (p->above >= 0 && (n = read(p->above, e, sizeof(e))) > 0) {
        for (unsigned i = 0; i < n / sizeof(*e); ++i) {
            struct finger* f = p->up_slot >= 0 && p->up_slot < SLOTS ? &p->up[p->up_slot] : NULL;
            if (e[i].type == EV_SYN && e[i].code == SYN_REPORT) {
                for (int k = 0; act && k < SLOTS; ++k) {
                    const int slot = SLOTS + SPOTS + k;
                    tell(p, slot, p->down_slots >> slot & 1, p->up[k].down, p->up[k].x, p->up[k].y);
                }
                if (act) {
                    tell_end(p);
                }
            } else if (e[i].type == EV_ABS && e[i].code == ABS_MT_SLOT) {
                p->up_slot = e[i].value;
            } else if (e[i].type == EV_ABS && f) {
                if (e[i].code == ABS_MT_TRACKING_ID) {
                    f->down = e[i].value >= 0;
                } else if (e[i].code == ABS_MT_POSITION_X) {
                    f->x = place(p, 1, 0, e[i].value);
                } else if (e[i].code == ABS_MT_POSITION_Y) {
                    f->y = place(p, 1, 1, e[i].value);
                }
            }
        }
    }
}

static void pad_read(struct pad* p) {
    pad_events(p, 1);
}

static void pad_read_raw(struct pad* p) {
    pad_events(p, 0);
}

static void pad_tick(struct pad* p) { // 60 times a second
    ++p->tick;
    for (int i = 0; i < SLOTS; ++i) {
        if (p->now[i].down && p->now[i].key < 0) {
            p->touched_at = p->tick;
        }
    }
    const float ghost = p->direct && p->tick - p->touched_at > 90 ? GHOST : 0, step = ghost > p->ghost ? .008f : .03f;
    if (p->ghost != ghost) {
        p->ghost = fabsf(ghost - p->ghost) <= step ? ghost : p->ghost + (ghost > p->ghost ? step : -step);
        p->moved = 1;
    }
    if (p->direct) {
        return;
    }
    if (p->lead >= 0) {
        if (!p->slid && !p->dragging && p->tick - p->down_at >= PRESS_TICKS) {
            p->dragging = 1;
            ripple(p, p->last_x, p->last_y, 2);
        }
        const double ex = p->last_x - p->held_x, ey = p->last_y - p->held_y, e = hypot(ex, ey);
        if (e > SLACK) {
            p->held_x += ex * (1 - SLACK / e), p->held_y += ey * (1 - SLACK / e);
        }
        const double x = euro_step(&p->fx, p->held_x), y = euro_step(&p->fy, p->held_y);
        const double mx = x - p->aim_x, my = y - p->aim_y;
        p->aim_x = x, p->aim_y = y;
        p->speed += (hypot(mx, my) * 60 - p->speed) * .75;
        if (mx || my) {
            move_by(p, mx * gain(p->speed), my * gain(p->speed));
        }
        memmove(p->trail + 1, p->trail, sizeof(*p->trail) * (TRAIL - 1));
        p->trail[0].x = p->last_x, p->trail[0].y = p->last_y, p->trail[0].at = p->tick;
        if (p->trails < TRAIL) {
            ++p->trails;
        }
    }
    while (p->trails && p->tick - p->trail[p->trails - 1].at >= TRAIL) {
        --p->trails;
    }
    const int down = p->dragging || p->click > 0;
    if (p->click > 0) {
        --p->click;
    }
    if (down || p->out_down) {
        tell(p, 0, p->out_down, down, p->px, p->py);
        tell_end(p);
        p->out_down = down, p->seen_at = p->tick;
    }
}

// ---- drawing: into ordinary memory, then the changed rows to the panel

static uint32_t base[W * H], canvas[W * H];

static void blend(uint32_t* at, int r, int g, int b, float a) {
    if (a <= 0) {
        return;
    }
    if (a > 1) {
        a = 1;
    }
    const int old = *at, or = old >> 16 & 255, og = old >> 8 & 255, ob = old & 255;
    *at = (int)(or +(r - or) * a) << 16 | (int)(og + (g - og) * a) << 8 | (int)(ob + (b - ob) * a);
}

// glow: a soft disc; ring: a thin circle
static void mark(uint32_t* to, int ring, float x, float y, float radius, float alpha) {
    const float reach = radius + 3;
    for (int j = fmaxf(y - reach, 0); j < y + reach && j < H; ++j) {
        for (int i = fmaxf(x - reach, 0); i < x + reach && i < W; ++i) {
            const float d = hypotf(i + .5f - x, j + .5f - y), f = 1 - d / radius;
            blend(to + j * W + i, 120, 200, 255, alpha * (ring ? 2 - fabsf(d - radius) : f > 0 ? f * f : 0));
        }
    }
}

// The canvas for this tick; which rows changed since the last
static void pad_draw(struct pad* p, int* from, int* to) {
    static int old_from = 0, old_to = H, was_direct = -1;
    if (was_direct != p->direct) {
        screens_surface(base, p->direct), was_direct = p->direct;
        old_from = 0, old_to = H;
    }
    memcpy(canvas + old_from * W, base + old_from * W, (old_to - old_from) * W * 4);
    int a = H, b = 0;
#define MARK(ring, x, y, r, alpha)                                                                                     \
    do {                                                                                                               \
        mark(canvas, ring, x, y, r, alpha);                                                                            \
        a = fminf(a, (y) - (r) - 4), b = fmaxf(b, (y) + (r) + 5);                                                      \
    } while (0)
    if (!p->direct) {
        for (int i = p->trails - 1; i > 0; --i) {
            const float x0 = p->trail[i].x, y0 = p->trail[i].y, x1 = p->trail[i - 1].x, y1 = p->trail[i - 1].y;
            const int steps = fminf(fmaxf(hypotf(x1 - x0, y1 - y0) / PX(9.f), 1), 24);
            for (int s = 0; s < steps; ++s) {
                const float f = s / (float)steps, age = (p->tick - p->trail[i].at - f) / TRAIL;
                if (age >= 0 && age < 1) {
                    MARK(0, x0 + (x1 - x0) * f, y0 + (y1 - y0) * f, PX(29) * (1 - age * .6f),
                         .38f * (1 - age) * (1 - age));
                }
            }
        }
        const float r = (p->tick - p->ripple_at) / 25.f;
        if (r < 1) {
            MARK(1, p->ripple_x, p->ripple_y, p->ripple_kind == 1 ? PX(32 + 45 * r) : PX(85 - 40 * r), .7f * (1 - r));
        }
        const int age = p->tick - p->down_at;
        if (p->lead >= 0 && !p->slid && !p->dragging && age > CHARGE_FROM) {
            const float f = fminf(1, (age - CHARGE_FROM) / (float)(PRESS_TICKS - CHARGE_FROM)), e = f * f * (3 - 2 * f);
            MARK(1, p->last_x, p->last_y, PX(93 - 50 * e), .2f + .6f * e);
        }
    }
    for (int i = 0; i < SLOTS; ++i) {
        if (p->now[i].down && (p->direct || i == p->lead || p->now[i].key >= 0)) {
            const int strong = p->dragging || p->direct;
            MARK(0, p->now[i].x, p->now[i].y, PX(strong ? 64 : 54), strong ? .75f : .6f);
            MARK(1, p->now[i].x, p->now[i].y, PX(strong ? 43 : 38), strong ? 1.f : .6f);
        }
    }
    a = a < 0 ? 0 : a, b = b > H ? H : b;
    if (a > b) {
        a = b = 0;
    }
    *from = old_to > old_from ? (b > a && a < old_from ? a : old_from) : a;
    *to = old_to > old_from ? (b > old_to ? b : old_to) : b;
    old_from = a, old_to = b;
    p->moved = 0;
}
