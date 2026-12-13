/* The stick arithmetic of RG DS OS's pad (rgds-pad.c), kept free of Linux headers so tests/test_rgds_pad.py can run
 * it on any computer.
 *
 * It is the arithmetic of ROCKNIX's rocknix-singleadc-joypad driver, which the RG DS ran until the mainline input
 * drivers (docs/OWN_BSP_PLAN.md, Phase C step 2), so the sticks feel the same: each raw ADC reading times the scale,
 * minus the same at the moment the pad was opened (the rest position); a scaled radial deadzone per stick; a gain
 * ("tuning", in percent) per direction; clamping to +-max; and an inversion per axis. Integer maths throughout, in
 * the same order as the driver, so the values match it to the unit.
 */
#ifndef RGDS_PAD_AXES_H
#define RGDS_PAD_AXES_H

#include <stdio.h>
#include <string.h>

/* The RG DS's settings, from its device tree for ROCKNIX's driver (button-adc-scale, -deadzone, abs_*-tuning). */
#define RGDS_PAD_SCALE 2
#define RGDS_PAD_MAX (1800 / 2 * RGDS_PAD_SCALE) /* ADC_MAX_VOLTAGE / 2, times the scale */
#define RGDS_PAD_DEADZONE 64
#define RGDS_PAD_TUNING 250
#define RGDS_PAD_FUZZ 32
#define RGDS_PAD_FLAT 32

/* The ABS codes adc-joystick reports for mux states 0..3 (the RG DS tree maps state N to these, raw), and the pad
 * axis each state becomes, as ROCKNIX's driver reported it. That driver drives the mux select lines inverted against
 * mainline's gpio-mux: its channel c sets (sel_a, sel_b) = (1,1), (1,0), (0,1), (0,0) for c = 0..3, which is mux
 * state 3, 1, 2, 0. With its amux-channel-mapping <1 0 2 3> and report types ABS_RY, ABS_RX, ABS_Y, ABS_X (and
 * invert-absx, -absy, -absry) that makes: state 0 -> X inverted, 1 -> RY inverted, 2 -> Y inverted, 3 -> RX. Its
 * sticks for the radial deadzone pair its adcs 0+1 (states 1 and 3, the right stick) and 2+3 (states 2 and 0, the
 * left). Mainline's own channel names agree (state 0 left_x, 1 right_x, 2 left_y, 3 right_y). tests/test_rgds_pad.py
 * derives this table from the driver's switch again. */
#define RGDS_PAD_ABS_X 0x00
#define RGDS_PAD_ABS_Y 0x01
#define RGDS_PAD_ABS_RX 0x03
#define RGDS_PAD_ABS_RY 0x04
static const int rgds_pad_state_code[4] = {RGDS_PAD_ABS_X, RGDS_PAD_ABS_Y, RGDS_PAD_ABS_RX, RGDS_PAD_ABS_RY};
static const int rgds_pad_state_axis[4] = {RGDS_PAD_ABS_X, RGDS_PAD_ABS_RY, RGDS_PAD_ABS_Y, RGDS_PAD_ABS_RX};
static const int rgds_pad_state_invert[4] = {1, 1, 1, 0};
/* each stick's two mux states: right (RY, RX), left (Y, X) */
static const int rgds_pad_stick_states[2][2] = {{1, 3}, {2, 0}};

struct rgds_pad_axis {
    int code;   /* the ABS_* code reported */
    int invert; /* report the value negated */
    int cal;    /* raw * scale at the rest position */
    int value;  /* the last value worked out, before inversion */
};

/* The kernel's int_sqrt: the floor of the square root. */
static inline long rgds_pad_isqrt(long x) {
    long r = 0, bit = 1L << 30;
    if (x <= 0) {
        return 0;
    }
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

static inline int rgds_pad_tune(int value) {
    /* ADC_DATA_TUNING(x, p) = (x * p) / 100, the same percentage both ways on the RG DS */
    if (value != 0) {
        value = (value * RGDS_PAD_TUNING) / 100;
    }
    if (value > RGDS_PAD_MAX) {
        value = RGDS_PAD_MAX;
    }
    if (value < -RGDS_PAD_MAX) {
        value = -RGDS_PAD_MAX;
    }
    return value;
}

/* One stick: two raw readings in, both axes' values worked out (x->value, y->value). Returns 0 when either reading
 * is 0, which the driver takes as a failed read and skips (the values then stay as they were). */
static inline int rgds_pad_stick(struct rgds_pad_axis* x, int raw_x, struct rgds_pad_axis* y, int raw_y) {
    int vx, vy, mag, max = RGDS_PAD_MAX, dz = RGDS_PAD_DEADZONE;
    if (raw_x == 0 || raw_y == 0) {
        return 0;
    }
    vx = raw_x * RGDS_PAD_SCALE - x->cal;
    vy = raw_y * RGDS_PAD_SCALE - y->cal;
    mag = (int)rgds_pad_isqrt((long)vx * vx + (long)vy * vy);
    if (dz) {
        if (mag <= dz) {
            vx = 0;
            vy = 0;
        } else {
            /* the driver's order of operations, which keeps the products inside an int */
            vx = (((max * vx) / mag) * (mag - dz)) / (max - dz);
            vy = (((max * vy) / mag) * (mag - dz)) / (max - dz);
        }
    }
    x->value = rgds_pad_tune(vx);
    y->value = rgds_pad_tune(vy);
    return 1;
}

static inline int rgds_pad_report(const struct rgds_pad_axis* a) {
    return a->invert ? -a->value : a->value;
}

/* ---- Calibration (issue #8) -------------------------------------------------------------------------------------
 *
 * The driver's arithmetic above assumes every stick travels the same way in all four directions: a 250 % gain,
 * clamped per axis. A stick that travels less one way never reaches full there, and one that travels more is cut
 * square at its corners. A calibration measures how far this stick actually goes each way (the extents, in the same
 * units as raw * scale - rest), and then each direction is scaled by its own extent, a radial deadzone at the centre
 * and at the rim is applied, and the result is clamped as a circle. With no calibration the driver's arithmetic is
 * kept unchanged.
 *
 * Saved by rgds-pad as text, one stick a line, its two axes in the order of rgds_pad_stick_states:
 *   left=<a min> <a max> <b min> <b max>
 *   right=...
 *   deadzone_inner=8      (percent of the travel, at the centre)
 *   deadzone_outer=6      (percent of the travel, at the rim: full output before the very edge) */
#define RGDS_PAD_CAL_MIN_EXTENT 300  /* less than this a direction did not move: not a calibration */
#define RGDS_PAD_CAL_MAX_EXTENT 2100 /* more than the ADC can give: not a reading */
#define RGDS_PAD_CAL_INNER 8
#define RGDS_PAD_CAL_OUTER 6

struct rgds_pad_cal {
    int valid;
    int lo[2], hi[2]; /* per axis (a, b): how far it went below and above the rest position, both positive */
    int inner, outer; /* deadzones, percent */
};

static inline void rgds_pad_cal_reset(struct rgds_pad_cal* c) {
    c->valid = 0;
    c->lo[0] = c->lo[1] = c->hi[0] = c->hi[1] = 0;
    c->inner = RGDS_PAD_CAL_INNER;
    c->outer = RGDS_PAD_CAL_OUTER;
}

static inline int rgds_pad_cal_extent_ok(int e) {
    return e >= RGDS_PAD_CAL_MIN_EXTENT && e <= RGDS_PAD_CAL_MAX_EXTENT;
}

/* Extents from what a recording saw (the lowest and highest value of each axis): 1 if every direction moved enough. */
static inline int rgds_pad_cal_from_range(struct rgds_pad_cal* c, const int min[2], const int max[2]) {
    for (int i = 0; i < 2; i++) {
        if (!rgds_pad_cal_extent_ok(-min[i]) || !rgds_pad_cal_extent_ok(max[i])) {
            return 0;
        }
    }
    for (int i = 0; i < 2; i++) {
        c->lo[i] = -min[i];
        c->hi[i] = max[i];
    }
    c->valid = 1;
    return 1;
}

static inline int rgds_pad_clamp_percent(int v, int lo, int hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

/* One line of the saved file into the two sticks (0 the right one, 1 the left, as rgds_pad_stick_states). Unknown or
 * broken lines are ignored, so a stick with a bad line keeps the driver's arithmetic. */
static inline void rgds_pad_cal_line(const char* line, struct rgds_pad_cal cal[2]) {
    int v[4], n;
    struct rgds_pad_cal c;
    if (sscanf(line, "deadzone_inner=%d", &n) == 1) {
        cal[0].inner = cal[1].inner = rgds_pad_clamp_percent(n, 0, 40);
        return;
    }
    if (sscanf(line, "deadzone_outer=%d", &n) == 1) {
        cal[0].outer = cal[1].outer = rgds_pad_clamp_percent(n, 0, 40);
        return;
    }
    int stick = strncmp(line, "left=", 5) == 0 ? 1 : strncmp(line, "right=", 6) == 0 ? 0 : -1;
    if (stick < 0 || sscanf(strchr(line, '=') + 1, "%d %d %d %d", &v[0], &v[1], &v[2], &v[3]) != 4) {
        return;
    }
    rgds_pad_cal_reset(&c);
    {
        const int min[2] = {-v[0], -v[2]}, max[2] = {v[1], v[3]};
        if (rgds_pad_cal_from_range(&c, min, max)) {
            for (int i = 0; i < 2; i++) {
                cal[stick].lo[i] = c.lo[i];
                cal[stick].hi[i] = c.hi[i];
            }
            cal[stick].valid = 1;
        }
    }
}

/* One stick with its calibration: each direction over its own extent (in thousandths), the deadzones, a round
 * clamp. Same contract as rgds_pad_stick. */
static inline int rgds_pad_stick_cal(struct rgds_pad_axis* x, int raw_x, struct rgds_pad_axis* y, int raw_y,
                                     const struct rgds_pad_cal* c) {
    long long nx, ny, mag, inner, span, m;
    int vx, vy;
    if (!c->valid) {
        return rgds_pad_stick(x, raw_x, y, raw_y);
    }
    if (raw_x == 0 || raw_y == 0) {
        return 0;
    }
    vx = raw_x * RGDS_PAD_SCALE - x->cal;
    vy = raw_y * RGDS_PAD_SCALE - y->cal;
    nx = (long long)vx * 1000 / (vx < 0 ? c->lo[0] : c->hi[0]);
    ny = (long long)vy * 1000 / (vy < 0 ? c->lo[1] : c->hi[1]);
    mag = rgds_pad_isqrt((long)(nx * nx + ny * ny));
    inner = c->inner * 10LL;
    span = 1000 - inner - c->outer * 10LL;
    if (span < 100) {
        span = 100;
    }
    if (mag <= inner) {
        x->value = y->value = 0;
        return 1;
    }
    m = (mag - inner) * 1000 / span;
    if (m > 1000) {
        m = 1000;
    }
    x->value = (int)(nx * m * RGDS_PAD_MAX / (mag * 1000));
    y->value = (int)(ny * m * RGDS_PAD_MAX / (mag * 1000));
    return 1;
}

/* While a calibration is recorded: the stick as it is, centred and scaled but with no deadzone or gain, so the
 * extents can be read off it (and the hardware test can draw the real travel). */
static inline int rgds_pad_stick_raw(struct rgds_pad_axis* x, int raw_x, struct rgds_pad_axis* y, int raw_y) {
    if (raw_x == 0 || raw_y == 0) {
        return 0;
    }
    x->value = raw_x * RGDS_PAD_SCALE - x->cal;
    y->value = raw_y * RGDS_PAD_SCALE - y->cal;
    return 1;
}

#endif
