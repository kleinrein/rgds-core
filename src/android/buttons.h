// buttons.h: the handheld's buttons under an Android game. Android sees them as the pad every game knows (an Xbox 360
// one, A where the handheld says A). For a game that only takes touches, each button can be given a place on the screen
// instead, set on the lower panel and kept for each game: a finger lands there while it is held; the D-pad and the sticks
// are a finger that is put down there and pushed.
#pragma once
#include <stdlib.h>
#include <sys/stat.h>
#include "pad.h"

enum {
    CROSS = 10, // the D-pad's place in the list of spots, then the two sticks
    LEFT_STICK,
    RIGHT_STICK,
    PUSH = PX(100), // how far a stick's finger goes
    REACH = 6500    // from here on, of 32767, a stick is pushed
};

struct buttons {
    int in, out;    // the handheld's pad, and the one made for Android
    int held[4];    // the D-pad: up, down, left, right
    int stick[4];   // x, y, x, y, to 32767
    int range[4];   // what the handheld's sticks reach
    int out_at[3];  // a pushed finger: 0 up, 1 just down, 2 pushed
    int sent[3][2]; // where that finger is
    int editing, chosen, grabbed, changed;
    struct spot spots[SPOTS];
    char path[256];
};

static const struct {
    uint16_t from, to;
} keys[10] = {{BTN_EAST, BTN_SOUTH},  {BTN_SOUTH, BTN_EAST},   {BTN_NORTH, BTN_NORTH}, {BTN_WEST, BTN_WEST},
              {BTN_TL, BTN_TL},       {BTN_TR, BTN_TR},        {BTN_TL2, 0},           {BTN_TR2, 0},
              {BTN_START, BTN_START}, {BTN_SELECT, BTN_SELECT}};

static const uint16_t sticks[4] = {ABS_X, ABS_Y, ABS_RX, ABS_RY};

static int buttons_open(struct buttons* b, const char* device) {
    memset(b, 0, sizeof(*b));
    b->chosen = b->grabbed = -1;
    b->in = open(device, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    b->out = open("/dev/uinput", O_RDWR | O_NONBLOCK | O_CLOEXEC);
    for (int i = 0; i < 4; ++i) {
        struct input_absinfo a = {.maximum = 0};
        ioctl(b->in, EVIOCGABS(sticks[i]), &a);
        b->range[i] = a.maximum > 0 ? a.maximum : 32767;
    }
    ioctl(b->out, UI_SET_EVBIT, EV_KEY);
    ioctl(b->out, UI_SET_EVBIT, EV_ABS);
    for (int i = 0; i < 10; ++i) {
        if (keys[i].to) {
            ioctl(b->out, UI_SET_KEYBIT, keys[i].to);
        }
    }
    ioctl(b->out, UI_SET_KEYBIT, BTN_THUMBL);
    ioctl(b->out, UI_SET_KEYBIT, BTN_THUMBR);
    const int axes[][3] = {{ABS_X, -32767, 32767},  {ABS_Y, -32767, 32767}, {ABS_RX, -32767, 32767},
                           {ABS_RY, -32767, 32767}, {ABS_Z, 0, 255},        {ABS_RZ, 0, 255},
                           {ABS_HAT0X, -1, 1},      {ABS_HAT0Y, -1, 1}};
    for (unsigned i = 0; i < sizeof(axes) / sizeof(*axes); ++i) {
        struct uinput_abs_setup a = {.code = axes[i][0], .absinfo = {.minimum = axes[i][1], .maximum = axes[i][2]}};
        ioctl(b->out, UI_ABS_SETUP, &a);
    }
    struct uinput_setup setup = {.id = {.bustype = BUS_USB, .vendor = 0x45e, .product = 0x28e, .version = 0x110},
                                 .name = "RG DS pad"};
    return b->in < 0 || b->out < 0 || ioctl(b->out, UI_DEV_SETUP, &setup) || ioctl(b->out, UI_DEV_CREATE) ? -1 : 0;
}

// This game's places: a line each, which spot and where in the game's picture
static void buttons_load(struct buttons* b, const char* path) {
    snprintf(b->path, sizeof(b->path), "%s", path);
    FILE* file = fopen(path, "r");
    int i, x, y;
    while (file && fscanf(file, "%d %d %d", &i, &x, &y) == 3) {
        if (i >= 0 && i < SPOTS && x >= 0 && x < W && y >= 0 && y < H) {
            b->spots[i] = (struct spot){1, x, y};
        }
    }
    if (file) {
        fclose(file);
    }
}

static void buttons_save(const struct buttons* b) {
    char beside[270];
    snprintf(beside, sizeof(beside), "%s.new", b->path);
    FILE* file = *b->path ? fopen(beside, "w") : NULL;
    if (!file) {
        return;
    }
    for (int i = 0; i < SPOTS; ++i) {
        if (b->spots[i].on) {
            fprintf(file, "%d %d %d\n", i, b->spots[i].x, b->spots[i].y);
        }
    }
    if (fclose(file) || rename(beside, b->path)) {
        perror(b->path);
    }
}

static void finger_at(struct buttons* b, struct pad* p, int i, int down, int x, int y) {
    const int slot = SLOTS + i;
    tell(p, slot, p->down_slots >> slot & 1, down, x, y);
    if (i >= CROSS) {
        b->sent[i - CROSS][0] = x, b->sent[i - CROSS][1] = y;
    }
}

// The D-pad (0) or a stick (1, 2) as Android has it: axes, or a pushed finger
static void lean(struct buttons* b, struct pad* p, int which) {
    int x, y;
    if (which) {
        x = b->stick[which * 2 - 2], y = b->stick[which * 2 - 1];
    } else {
        x = (b->held[3] - b->held[2]) * 32767, y = (b->held[1] - b->held[0]) * 32767;
    }
    const struct spot* s = &b->spots[CROSS + which];
    if (b->editing) {
        return;
    }
    if (!s->on) {
        put(b->out, EV_ABS, which == 0 ? ABS_HAT0X : which == 1 ? ABS_X : ABS_RX, which ? x : (x > 0) - (x < 0));
        put(b->out, EV_ABS, which == 0 ? ABS_HAT0Y : which == 1 ? ABS_Y : ABS_RY, which ? y : (y > 0) - (y < 0));
        put(b->out, EV_SYN, SYN_REPORT, 0);
        return;
    }
    const double far = hypot(x, y);
    int* at = &b->out_at[which];
    if (far < (*at ? REACH * .8 : REACH)) {
        if (*at) {
            finger_at(b, p, CROSS + which, 0, 0, 0), tell_end(p);
        }
        *at = 0;
    } else if (!*at) {
        finger_at(b, p, CROSS + which, 1, s->x, s->y), tell_end(p); // where the game's own stick begins
        *at = 1;
    } else if (*at == 2) {
        const double push = PUSH * fmin(far, 32767) / 32767 / far;
        const int to_x = s->x + (int)(x * push), to_y = s->y + (int)(y * push);
        if (to_x != b->sent[which][0] || to_y != b->sent[which][1]) {
            finger_at(b, p, CROSS + which, 1, to_x, to_y), tell_end(p);
        }
    }
}

static void buttons_release(struct buttons* b, struct pad* p) {
    for (int i = 0; i < 10; ++i) {
        if (keys[i].to) {
            put(b->out, EV_KEY, keys[i].to, 0);
        }
    }
    for (int i = 0; i < SPOTS; ++i) {
        if (p->down_slots >> (SLOTS + i) & 1) {
            finger_at(b, p, i, 0, 0, 0);
        }
    }
    put(b->out, EV_ABS, ABS_Z, 0), put(b->out, EV_ABS, ABS_RZ, 0);
    put(b->out, EV_ABS, ABS_HAT0X, 0), put(b->out, EV_ABS, ABS_HAT0Y, 0);
    for (int i = 0; i < 4; ++i) {
        put(b->out, EV_ABS, sticks[i], 0);
        b->held[i] = b->stick[i] = 0;
    }
    put(b->out, EV_SYN, SYN_REPORT, 0);
    tell_end(p);
    memset(b->out_at, 0, sizeof(b->out_at));
}

static void choose(struct buttons* b, int i) {
    if (b->chosen != i) {
        b->chosen = i, b->changed = 1;
    }
}

static void buttons_event(struct buttons* b, struct pad* p, const struct input_event* e) {
    if (e->type == EV_KEY && e->value != 2) {
        if (e->code >= BTN_DPAD_UP && e->code <= BTN_DPAD_RIGHT) {
            b->held[e->code - BTN_DPAD_UP] = e->value;
            if (b->editing && e->value) {
                choose(b, CROSS);
            }
            lean(b, p, 0);
            return;
        }
        for (int i = 0; i < 10; ++i) {
            if (keys[i].from != e->code) {
                continue;
            }
            if (b->editing) {
                if (e->value) {
                    choose(b, i);
                }
            } else if (b->spots[i].on) {
                finger_at(b, p, i, e->value, b->spots[i].x, b->spots[i].y), tell_end(p);
            } else {
                if (keys[i].to) {
                    put(b->out, EV_KEY, keys[i].to, e->value);
                } else { // the triggers, all the way
                    put(b->out, EV_ABS, e->code == BTN_TL2 ? ABS_Z : ABS_RZ, e->value ? 255 : 0);
                }
                put(b->out, EV_SYN, SYN_REPORT, 0);
            }
            return;
        }
        if ((e->code == BTN_THUMBL || e->code == BTN_THUMBR) && !b->editing) {
            put(b->out, EV_KEY, e->code, e->value), put(b->out, EV_SYN, SYN_REPORT, 0);
        }
    } else if (e->type == EV_ABS) {
        for (int i = 0; i < 4; ++i) {
            if (sticks[i] == e->code) {
                const int to = (int)fmin(fmax(e->value * 32767. / b->range[i], -32767), 32767);
                b->stick[i] = to;
                if (b->editing && abs(to) > 20000) {
                    choose(b, LEFT_STICK + i / 2);
                }
                lean(b, p, 1 + i / 2);
            }
        }
    }
}

static void buttons_tick(struct buttons* b, struct pad* p) { // 60 times a second: a finger is down before it moves
    for (int i = 0; i < 3; ++i) {
        if (b->out_at[i] == 1) {
            b->out_at[i] = 2;
            lean(b, p, i);
        }
    }
}

// ---- giving the buttons their places, on the lower panel

static void buttons_edit(struct buttons* b, struct pad* p, int on) {
    if (on) {
        buttons_release(b, p);
    } else {
        buttons_save(b);
    }
    b->editing = on, b->chosen = b->grabbed = -1, b->changed = 1;
}

// The first finger, while editing: x, y on the lower panel
static void buttons_touch(struct buttons* b, struct pad* p, int down, int was, int x, int y) {
    if (!down) {
        const int key = was && b->grabbed < 0 ? key_at(x, y) : -1;
        b->grabbed = -1;
        if (key == KEY_DONE) {
            buttons_edit(b, p, 0);
        } else if (key == KEY_REMOVE && b->chosen >= 0) {
            b->spots[b->chosen].on = 0, b->changed = 1;
        }
        return;
    }
    const int gx = (int)view_x(x), gy = (int)view_y(y);
    if (!was) {
        if (key_at(x, y) >= 0) {
            return;
        }
        double best = PX(60);
        for (int i = 0; i < SPOTS; ++i) {
            const double far = hypot(b->spots[i].x - gx, b->spots[i].y - gy);
            if (b->spots[i].on && far < best) {
                best = far, b->grabbed = i;
            }
        }
        if (b->grabbed < 0) {
            b->grabbed = b->chosen;
        }
        if (b->grabbed >= 0) {
            choose(b, b->grabbed);
        }
    }
    if (b->grabbed >= 0) {
        b->spots[b->grabbed] = (struct spot){1, gx, gy};
        b->changed = 1;
    }
}
