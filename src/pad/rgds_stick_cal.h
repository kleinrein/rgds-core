/* The owner's stick calibration (Settings > Controls > Stick calibration), applied on top of the pad's own values: by
 * rgds-pad on the RG DS, by the rocknix-singleadc-joypad kernel driver on the RG DS Plus, and understood by the
 * launcher, which writes it. One file, so the three cannot disagree. Integer maths only and no headers beyond sscanf,
 * for the kernel's sake. tests/test_stick_cal.py checks it.
 *
 * Values are the pad's reported ones (+-RGDS_STICK_MAX). Each axis has the value it rests at and how far it travels
 * either way; that travel is stretched to the full range. The two deadzones are radial, in percent of the range: inside
 * the inner one a stick reads 0, and the outer one brings full deflection that much earlier. The defaults change
 * nothing at all. The launcher leaves the centres at 0 (the pad zeroes itself at every start; a resting offset is
 * covered by the inner deadzone, stick_calibration.hpp).
 *
 * As text: "inner outer" then "center negative positive" for left X, left Y, right X, right Y (14 numbers).
 */
#ifndef RGDS_STICK_CAL_H
#define RGDS_STICK_CAL_H

#ifndef __KERNEL__
#include <stdio.h>
#endif

#define RGDS_STICK_MAX 1800
#define RGDS_STICK_DEADZONE_MAX 30
#define RGDS_STICK_CENTER_MAX 600
#define RGDS_STICK_TRAVEL_MIN 450
#define RGDS_STICK_TRAVEL_MAX 3600

struct rgds_stick_axis_cal {
    int center, neg, pos;
};

struct rgds_stick_cal {
    int inner, outer;
    struct rgds_stick_axis_cal axis[4]; /* left X, left Y, right X, right Y */
};

static inline void rgds_stick_cal_reset(struct rgds_stick_cal* c) {
    int i;
    c->inner = c->outer = 0;
    for (i = 0; i < 4; i++) {
        c->axis[i].center = 0;
        c->axis[i].neg = c->axis[i].pos = RGDS_STICK_MAX;
    }
}

static inline int rgds_stick_within(int v, int low, int high) {
    return v >= low && v <= high;
}

/* Returns 1 and fills *out, or 0 and leaves it alone when the text is short or a number is out of range. */
static inline int rgds_stick_cal_parse(const char* text, struct rgds_stick_cal* out) {
    struct rgds_stick_cal c;
    int i;
    if (sscanf(text, "%d %d %d %d %d %d %d %d %d %d %d %d %d %d", &c.inner, &c.outer, &c.axis[0].center, &c.axis[0].neg,
               &c.axis[0].pos, &c.axis[1].center, &c.axis[1].neg, &c.axis[1].pos, &c.axis[2].center, &c.axis[2].neg,
               &c.axis[2].pos, &c.axis[3].center, &c.axis[3].neg, &c.axis[3].pos) != 14) {
        return 0;
    }
    if (!rgds_stick_within(c.inner, 0, RGDS_STICK_DEADZONE_MAX) ||
        !rgds_stick_within(c.outer, 0, RGDS_STICK_DEADZONE_MAX)) {
        return 0;
    }
    for (i = 0; i < 4; i++) {
        if (!rgds_stick_within(c.axis[i].center, -RGDS_STICK_CENTER_MAX, RGDS_STICK_CENTER_MAX) ||
            !rgds_stick_within(c.axis[i].neg, RGDS_STICK_TRAVEL_MIN, RGDS_STICK_TRAVEL_MAX) ||
            !rgds_stick_within(c.axis[i].pos, RGDS_STICK_TRAVEL_MIN, RGDS_STICK_TRAVEL_MAX)) {
            return 0;
        }
    }
    *out = c;
    return 1;
}

static inline int rgds_stick_isqrt(int x) {
    int r = 0, bit = 1 << 30;
    while (bit > x) {
        bit >>= 2;
    }
    while (bit) {
        if (x >= r + bit) {
            x -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}

static inline int rgds_stick_clamp(int v, int limit) {
    return v > limit ? limit : v < -limit ? -limit : v;
}

static inline int rgds_stick_stretch(const struct rgds_stick_axis_cal* a, int v) {
    int d = v - a->center;
    return rgds_stick_clamp(d * RGDS_STICK_MAX / (d < 0 ? a->neg : a->pos), 2 * RGDS_STICK_MAX);
}

/* One stick (0 left, 1 right), both axes in place. A measured stick is held to a circle, so one that overshoots on a
 * diagonal does not come out square; an unmeasured one is clamped per axis only, which keeps the default feel. */
static inline void rgds_stick_cal_apply(const struct rgds_stick_cal* c, int stick, int* x, int* y) {
    int nx = rgds_stick_stretch(&c->axis[stick * 2], *x);
    int ny = rgds_stick_stretch(&c->axis[stick * 2 + 1], *y);
    int mag = rgds_stick_isqrt(nx * nx + ny * ny);
    int inner = RGDS_STICK_MAX * c->inner / 100;
    int full = RGDS_STICK_MAX * (100 - c->outer) / 100;
    int want, i, measured = 0;
    if (mag <= inner) {
        *x = *y = 0;
        return;
    }
    want = (mag - inner) * RGDS_STICK_MAX / (full - inner);
    for (i = stick * 2; i < stick * 2 + 2; i++) {
        measured |= c->axis[i].center != 0 || c->axis[i].neg != RGDS_STICK_MAX || c->axis[i].pos != RGDS_STICK_MAX;
    }
    if (measured && want > RGDS_STICK_MAX) {
        want = RGDS_STICK_MAX;
    }
    *x = rgds_stick_clamp(nx * want / mag, RGDS_STICK_MAX);
    *y = rgds_stick_clamp(ny * want / mag, RGDS_STICK_MAX);
}

#endif
