// Checks the code the emulator uses for films and wait loops against plain C, through the real code
// generator: the byte instructions with their GE flags, wait loops with and without the shortcut
// (run twice, once with RGDS_NO_SPIN=1, and compare the output), and the YUV to RGB conversion.
// See test_film.sh.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "arm/jit/jit.h"
#include "arm/media.h"
#include "cpu.h"
#include "emulator.h"
#include "services/y2r.h"
#include "video/gpu.h"

static u8* mem;
static ArmCore* cpu;
static u64 seed = 88172645463325252ull;
static u32 rnd(void) {
    u64 s = seed;
    s ^= s << 13, s ^= s >> 7, s ^= s << 17;
    seed = s;
    u32 v = s >> 16;
    // plenty of the edges: 0, 7f, 80, ff and equal bytes
    static const u8 edge[] = {0, 1, 0x7f, 0x80, 0x81, 0xff};
    if (s >> 62) return v;
    for (int i = 0; i < 4; i++) v = (v & ~(0xffu << 8 * i)) | (u32) edge[(v >> 8 * i) % 6] << 8 * i;
    return v;
}
#define PAR(pre, op, d, n, m) (0xe6000f10 | (pre) << 20 | (n) << 16 | (d) << 12 | (op) << 5 | (m))
#define SEL(d, n, m) (0xe6800fb0 | (n) << 16 | (d) << 12 | (m))
static void put(u32 at, const u32* p, int n) { memcpy(mem + at, p, 4 * n); }

// RGDS_INTERPRET=1 goes through the plain interpreter of the same instructions instead
static void run(void) {
    if (g_jit_config.ir_interpret) jit_exec(get_jitblock(cpu, cpu->cpsr.jitattrs, cpu->r[15]));
    else arm_exec_jit(cpu);
}

static int bytes(void) {
    u32 prog[] = {0xe0906001 /* adds r6,r0,r1 */, PAR(5, 4, 2, 0, 1), SEL(3, 4, 5), PAR(5, 7, 7, 0, 1),
                  SEL(8, 4, 5), PAR(1, 7, 9, 0, 1), SEL(10, 4, 5), 0xe0a0b001 /* adc r11,r0,r1 */,
                  PAR(6, 4, 12, 0, 1), PAR(6, 7, 4, 4, 5), PAR(7, 4, 5, 5, 0), PAR(2, 7, 14, 0, 1),
                  // the result is not wanted here, only the flags
                  PAR(5, 7, 1, 1, 0), 0xe3a01000 /* mov r1,#0 */, 0xea000010};
    put(0x10000, prog, sizeof prog / 4);
    int bad = 0;
    for (int n = 0; n < 200000; n++) {
        ArmCore w = {}, *W = &w;
        u32 r[16] = {};
        for (int i = 0; i < 6; i++) r[i] = cpu->r[i] = rnd();
        cpu->cpsr.w = w.cpsr.w = 0x10 | (rnd() & 0xf80f0000);
        cpu->r[15] = 0x10000;
        cpu->cycles = 1;
        run();
        u64 sum = (u64) r[0] + r[1];
        r[6] = sum;
        w.cpsr.n = r[6] >> 31, w.cpsr.z = !r[6], w.cpsr.c = sum >> 32;
        w.cpsr.v = (~(r[0] ^ r[1]) & (r[0] ^ r[6])) >> 31;
        r[2] = media_uadd8(W, r[0], r[1]), r[3] = media_sel(W, r[4], r[5]);
        r[7] = media_usub8(W, r[0], r[1]), r[8] = media_sel(W, r[4], r[5]);
        r[9] = media_ssub8(W, r[0], r[1]), r[10] = media_sel(W, r[4], r[5]);
        r[11] = r[0] + r[1] + w.cpsr.c;
        r[12] = media_uqadd8(W, r[0], r[1]);
        r[4] = media_uqsub8(W, r[4], r[5]);
        r[5] = media_uhadd8(W, r[5], r[0]);
        r[14] = media_qsub8(W, r[0], r[1]);
        media_usub8(W, r[1], r[0]);
        r[1] = 0;
        if (memcmp(cpu->r, r, 60) || cpu->cpsr.w != w.cpsr.w) {
            if (!bad++) {
                printf("bytes differ, cpsr %08x want %08x\n", cpu->cpsr.w, w.cpsr.w);
                for (int i = 0; i < 15; i++) printf(" r%d %08x want %08x\n", i, cpu->r[i], r[i]);
            }
        }
    }
    printf("bytes: %d of 200000 differ\n", bad);
    return bad;
}

static void loops(void) {
    static const struct { const char* name; int n; u32 p[8]; } t[] = {
        {"waits, writes the same flag", 6, {0xe5901000, 0xe5c12000, 0xe5943000, 0xe3530000, 0x0afffffa, 0xeafffffe}},
        {"waits, exit first", 5, {0xe5943000, 0xe3530000, 0x1a000010, 0xeafffffb, 0xeafffffe}},
        {"flips a word every pass", 6, {0xe5941000, 0xe0213002, 0xe5843000, 0xe3560000, 0x0afffffa, 0xeafffffe}},
        {"counts a register", 4, {0xe2811001, 0xe3560000, 0x0afffffc, 0xeafffffe}},
        {"writes its own pointer", 6, {0xe5941000, 0xe5841004, 0xe5943004, 0xe3560000, 0x0afffffa, 0xeafffffe}},
        {"counts a word", 6, {0xe5941000, 0xe2811001, 0xe5841000, 0xe3560000, 0x0afffffa, 0xeafffffe}},
    };
    for (int k = 0; k < 6; k++) {
        for (s64 c = 1; c < 200000; c = c * 3 + 1) {
            u32 at = 0x20000 + k * 0x1000;
            put(at, t[k].p, t[k].n);
            memset(mem + 0x40000, 0, 64);
            memset(cpu->r, 0, sizeof cpu->r);
            *(u32*) (mem + 0x40020) = 0x40030;
            cpu->r[0] = 0x40020, cpu->r[2] = 1, cpu->r[4] = 0x40000;
            cpu->r[15] = at;
            cpu->cpsr.w = 0x10;
            cpu->cycles = c;
            run();
            u32 h = 2166136261u;
            for (int i = 0; i < 64; i++) h = (h ^ mem[0x40000 + i]) * 16777619;
            for (int i = 0; i < 16; i++) h = (h ^ cpu->r[i]) * 16777619;
            printf("loop %s: %lld cycles, left %lld, state %08x\n", t[k].name, (long long) c,
                   (long long) cpu->cycles, h ^ cpu->cpsr.w);
        }
    }
}

// Random programs of arithmetic, shifts, multiplies, byte operations and conditions; the state each one
// leaves is printed, to compare a run with RGDS_NO_FLAGS=1 against one without.
static void programs(void) {
    seed = 0x9e3779b97f4a7c15ull;
    int show = getenv("SHOW") ? atoi(getenv("SHOW")) : -1;
    for (int n = 0; n < 20000; n++) {
        u32 at = 0x400000 + n * 128, p[27];
        for (int i = 0; i < 24; i++) {
            u32 a = rnd(), b = rnd() >> 3, cond = b & 3 ? 14 : (b >> 2) % 14, rd = (b >> 8) % 13;
            u32 regs = ((b >> 12) % 13) << 16 | rd << 12 | (a >> 4) % 13;
            u32 op = (b >> 20) & 15;
            switch ((b >> 24) % 10) {
                case 0: p[i] = 0x00100090 | rd << 16 | ((a >> 8) % 13) << 8 | (rd == 12 ? 1 : 12) | (a & BIT(21)) | (a >> 12) % 13 << 12; break;
                case 1: p[i] = 0x02000000 | (op | 0) << 21 | 1 << 20 | (regs & 0xff000) | (a & 0xfff); break;
                case 2: { static const u32 m[] = {PAR(5, 4, 0, 0, 0), PAR(5, 7, 0, 0, 0), PAR(1, 7, 0, 0, 0), SEL(0, 0, 0)};
                          p[i] = (m[a >> 6 & 3] & 0x0fffffff) | regs; break; }
                case 3: p[i] = op << 21 | 1 << 20 | regs | ((a >> 8) % 13) << 8 | (a & 3) << 5 | 0x10; break;
                case 4: // a branch, always forward
                    p[i] = 0x0a000000 | ((a >> 8) % (24 - i) - 1 & 0xffffff);
                    break;
                default: p[i] = op << 21 | 1 << 20 | regs | (a & 0xf80) | (a & 3) << 5; break;
            }
            // compares have no result; without S they would be other instructions
            p[i] |= cond << 28;
        }
        // what follows sets the flags again, or reads them
        static const u32 next[] = {0xe050e001 /* subs r14,r0,r1 */, 0xe0a0e001 /* adc r14,r0,r1 */,
            0xe3500003 /* cmp r0,#3 */, 0xe1b0e060 /* movs r14,r0,rrx */, 0x01a0e001 /* moveq r14,r1 */,
            0xe0c0e001 /* sbc r14,r0,r1 */, 0xe10fe000 /* mrs r14,cpsr */, 0xe1a0e001 /* mov r14,r1 */};
        p[24] = next[n & 7];
        p[25] = 0xe05e1002 /* subs r1,r14,r2 */, p[26] = 0xea000000 | (0x3000000 - (at + 112)) >> 2;
        put(at, p, 27);
        u32 h = 2166136261u;
        for (int k = 0; k < 12; k++) {
            for (int i = 0; i < 15; i++) cpu->r[i] = k & 1 ? rnd() : rnd() % 3;
            cpu->r[15] = at, cpu->cpsr.w = 0x10 | (rnd() & 0xf80f0000), cpu->cycles = 1;
            for (int j = 0; j < 40 && cpu->r[15] >= at && cpu->r[15] < at + 108; j++) cpu->cycles = k & 2 ? 24 : 1, run();
            for (int i = 0; i < 15; i++) h = (h ^ cpu->r[i]) * 16777619;
            h = (h ^ cpu->cpsr.w) * 16777619;
            if (n == show) {
                for (int i = 0; i < 27 && !k; i++) fprintf(stderr, "%08x\n", p[i]);
                for (int i = 0; i < 15; i++) fprintf(stderr, "%x ", cpu->r[i]);
                fprintf(stderr, "cpsr %x\n", cpu->cpsr.w);
            }
        }
        printf("program %d: %08x\n", n, h);
    }
}

// the conversion as it was
static void plain(Y2RData* q, u8* out) {
    int sz = (int[]) {4, 3, 2, 2}[q->outputFmt], yp = q->srcY.pitch, up = q->srcU.pitch, vp = q->srcV.pitch;
    int dp = q->dst.pitch / 8 / sz;
    u8 *Y = mem + q->srcY.addr, *U = mem + q->srcU.addr, *V = mem + q->srcV.addr;
    for (int y = 0; y < q->height; y++)
        for (int x = 0; x < q->width; x++) {
            float cy, u, v;
            if (q->inputFmt == 1) {
                cy = Y[y * yp + x] * (1 / 255.f);
                u = U[(y >> 1) * up + (x >> 1)] * (1 / 255.f);
                v = V[(y >> 1) * vp + (x >> 1)] * (1 / 255.f);
            } else {
                cy = Y[y * yp + 2 * x] * (1 / 255.f);
                u = Y[(y & ~1) * yp + 2 * x + 1] * (1 / 255.f);
                v = Y[(y | 1) * yp + 2 * x + 1] * (1 / 255.f);
            }
            cy *= q->coeffs.y_a;
            float r = cy + v * q->coeffs.r_v + q->coeffs.r_off;
            float g = cy + u * q->coeffs.g_u + v * q->coeffs.g_v + q->coeffs.g_off;
            float b = cy + u * q->coeffs.b_u + q->coeffs.b_off;
            r = fminf(fmaxf(r, 0), 1), g = fminf(fmaxf(g, 0), 1), b = fminf(fmaxf(b, 0), 1);
            int i = q->blockMode ? morton_swizzle(dp, x, y) : y * dp + x;
            if (q->outputFmt == 0)
                ((u32*) out)[i] = q->alpha | (u32) (b * 255) << 8 | (u32) (g * 255) << 16 | (u32) (r * 255) << 24;
            else if (q->outputFmt == 1)
                out[3 * i] = b * 255, out[3 * i + 1] = g * 255, out[3 * i + 2] = r * 255;
            else
                ((u16*) out)[i] = (u16) (b * 31) | (u16) (g * 63) << 5 | (u16) (r * 31) << 11;
        }
}

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static int film(void) {
    enum { SIZE = 1024 * 256 * 4 };
    static u8 want[SIZE];
    Y2RData* q = &ctremu.system.services.y2r;
    int bad = 0;
    double a = 0, b = 0;
    u8* out = mem + 0x800000;
    for (int n = 0; n < 600; n++) {
        static const int fmts[] = {0, 1, 3}, widths[] = {400, 512, 1024, 256, 404, 8};
        q->inputFmt = n & 1 ? 4 : 1;
        q->outputFmt = fmts[n / 2 % 3];
        q->blockMode = n / 6 & 1;
        q->width = widths[n / 12 % 6];
        q->height = 240;
        q->alpha = n & 8 ? 0xff : 0;
        int sz = (int[]) {4, 3, 2, 2}[q->outputFmt];
        for (int i = 0; i < 1024 * 480 * 2; i += 4) *(u32*) (mem + 0x100000 + i) = rnd();
        q->srcY.addr = 0x100000, q->srcY.pitch = q->width * (q->inputFmt == 4 ? 2 : 1);
        q->srcU.addr = 0x280000, q->srcV.addr = 0x2c0000, q->srcU.pitch = q->srcV.pitch = q->width / 2;
        q->dst.addr = 0x800000, q->dst.pitch = ((q->width + 7) & ~7) * sz * 8;
        // BT.601, and something of its own
        q->coeffs.y_a = n & 16 ? 1.1640625f : 1, q->coeffs.r_v = 1.59765625f, q->coeffs.g_v = -0.8125f;
        q->coeffs.g_u = -0.390625f, q->coeffs.b_u = 2.015625f + (n & 32 ? 0.03f : 0);
        q->coeffs.r_off = -0.8711f, q->coeffs.g_off = 0.5297f, q->coeffs.b_off = -1.0816f;
        memset(want, 0xa5, SIZE), memset(out, 0xa5, SIZE);
        double t0 = now();
        plain(q, want);
        double t1 = now();
        y2r_do_conversion(&ctremu.system);
        double t2 = now();
        a += t1 - t0, b += t2 - t1;
        if (memcmp(want, out, SIZE) && !bad++)
            printf("film differs: in %d out %d block %d width %d\n", q->inputFmt, q->outputFmt, q->blockMode, q->width);
    }
    printf("film: %d of 600 differ\n", bad);
    fprintf(stderr, "film ms before %.2f after %.2f\n", a / 600, b / 600);
    return bad;
}

int main() {
    mem = calloc(1, 64 << 20);
    ctremu.system.virtmem = mem;
    cpu = &ctremu.system.cpu;
    cpu->fastmem = mem;
    cpu_init(&ctremu.system);
    // the random programs are mapped, so that their blocks link
    for (int i = 1; i < 2; i++) {
        auto l2 = calloc(1024, sizeof(PageEntry));
        for (int k = 0; k < 1024; k++) ((PageEntry*) l2)[k].state = 1;
        ctremu.system.process.ptab[i] = l2;
    }
    g_jit_config.optimize = g_jit_config.linking = true;
    g_jit_config.max_block_instrs = 128;
    g_jit_config.ir_interpret = getenv("RGDS_INTERPRET") != nullptr;
    if (g_jit_config.ir_interpret) return programs(), 0;
    int bad = bytes();
    loops();
    programs();
    bad += film();
    return bad != 0;
}
