// Runs random geometry shaders through the interpreter and the compiler and
// compares every output, register and triangle.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "video/shaderjit/gshjit.h"

bool g_infologs;

static u32 seed;
static u32 rnd(u32 n) {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed % n;
}

static PICAInstr code[SHADER_CODE_SIZE];
static OpDesc descs[SHADER_OPDESC_SIZE];
static fvec4 uniforms[96];
static u8 ints[4][4];
static int pc, funcs[4][2], nfuncs, depth;
static u32 seen[64];

static void put(PICAInstr i) {
    seen[i.opcode]++;
    code[pc++] = i;
}

static u32 anysrc(void) {
    u32 k = rnd(4);
    return k == 0 ? rnd(16) : k < 3 ? 16 + rnd(16) : 32 + rnd(96);
}

static void arith(void) {
    static const u8 ops[] = {
        PICA_ADD, PICA_DP3, PICA_DP4, PICA_DPH, PICA_DST, PICA_MUL, PICA_SGE,
        PICA_SLT, PICA_FLR, PICA_MAX, PICA_MIN, PICA_RCP, PICA_RSQ, PICA_MOVA,
        PICA_MOV, PICA_DPHI, PICA_DSTI, PICA_SGEI, PICA_SLTI, PICA_CMP,
        PICA_MAD, PICA_MAD + 8, PICA_NOP};
    u8 op = ops[rnd(sizeof ops)];
    PICAInstr i = {};
    if (op >= PICA_MAD) {
        i.fmt5.opcode = op >> 3;
        i.fmt5.desc = rnd(32);
        i.fmt5.dest = rnd(32);
        i.fmt5.idx = rnd(4);
        if (i.fmt5.opcode & 1) {
            i.fmt5.src1 = rnd(32), i.fmt5.src2 = anysrc(), i.fmt5.src3 = rnd(32);
        } else {
            i.fmt5i.src1 = rnd(32), i.fmt5i.src2 = rnd(32), i.fmt5i.src3 = anysrc();
        }
    } else if (op == PICA_CMP) {
        i.fmt1c.opcode = PICA_CMP >> 1;
        i.fmt1c.desc = rnd(128);
        i.fmt1c.cmpx = rnd(8), i.fmt1c.cmpy = rnd(8);
        i.fmt1c.src1 = anysrc(), i.fmt1c.src2 = rnd(32), i.fmt1c.idx = rnd(4);
    } else {
        i.opcode = op;
        i.fmt1.desc = rnd(128);
        i.fmt1.dest = rnd(32);
        i.fmt1.idx = rnd(4);
        if (op == PICA_DPHI || op == PICA_DSTI || op == PICA_SGEI || op == PICA_SLTI) {
            i.fmt1i.src1 = rnd(32), i.fmt1i.src2 = anysrc();
        } else {
            i.fmt1.src1 = anysrc(), i.fmt1.src2 = rnd(32);
        }
    }
    put(i);
}

static void cond(PICAInstr* i, bool uniform) {
    if (uniform) i->fmt3.c = rnd(16);
    else i->fmt2.op = rnd(4), i->fmt2.refx = rnd(2), i->fmt2.refy = rnd(2);
}

static void emit(void) {
    PICAInstr i = {};
    i.opcode = PICA_SETEMIT;
    i.fmt4.vtxid = rnd(3), i.fmt4.prim = rnd(2), i.fmt4.inv = rnd(2);
    put(i);
    put((PICAInstr) {.opcode = PICA_EMIT});
}

static void block(int n, bool infunc) {
    depth++;
    while (n-- > 0) {
        u32 k = depth > 3 || pc > 380 ? 0 : rnd(20);
        if (k < 13) {
            arith();
        } else if (k < 15) {
            emit();
        } else if (k < 17) {
            int at = pc;
            bool uni = rnd(2);
            PICAInstr i = {.opcode = uni ? PICA_IFU : PICA_IFC};
            cond(&i, uni);
            put(i);
            block(1 + rnd(4), infunc);
            i.fmt2.dest = pc;
            if (rnd(2)) block(1 + rnd(4), infunc);
            i.fmt2.num = pc - i.fmt2.dest;
            code[at] = i;
        } else if (k == 17) {
            int at = pc;
            PICAInstr i = {.opcode = PICA_LOOP};
            i.fmt3.c = rnd(4);
            put(i);
            block(1 + rnd(4), infunc);
            put((PICAInstr) {.opcode = PICA_NOP});
            i.fmt3.dest = pc - 1;
            code[at] = i;
        } else if (k == 18) { // over a straight run
            int at = pc;
            bool uni = rnd(2);
            PICAInstr i = {.opcode = uni ? PICA_JMPU : PICA_JMPC};
            cond(&i, uni);
            put(i);
            for (int j = rnd(4); j >= 0; j--) arith();
            i.fmt2.dest = pc;
            i.fmt2.num = uni ? rnd(2) : 0;
            code[at] = i;
            put((PICAInstr) {.opcode = PICA_NOP});
        } else if (!infunc && nfuncs) {
            int f = rnd(nfuncs), op = rnd(3);
            PICAInstr i = {.opcode = PICA_CALL + op};
            if (op) cond(&i, op == 2);
            i.fmt2.dest = funcs[f][0], i.fmt2.num = funcs[f][1];
            put(i);
            put((PICAInstr) {.opcode = PICA_NOP});
        } else if (rnd(8) == 0) {
            put((PICAInstr) {.opcode = PICA_END}); // from any depth
        }
    }
    depth--;
}

static float value(void) {
    switch (rnd(12)) {
        case 0: return 0;
        case 1: return -0.f;
        case 2: return 1;
        case 3: return (int) rnd(40) - 20;
        case 4: return ((int) rnd(2000) - 1000) * 1e3f;
        default: return ((int) rnd(200001) - 100000) / 777.f;
    }
}

static bool same(const void* pa, const void* pb, size_t n) {
    const float *a = pa, *b = pb;
    for (size_t i = 0; i < n / 4; i++) {
        if (memcmp(a + i, b + i, 4) && !(isnan(a[i]) && isnan(b[i]))) return false;
    }
    return true;
}

static int bits(u32 v) {
    return __builtin_popcount(v);
}

static void fail(const char* what, int round, int prim) {
    fprintf(stderr, "%s differs: program %d, primitive %d\n", what, round, prim);
    exit(1);
}

static void setup(ShaderUnit* s, int entry) {
    memset(s, 0, sizeof *s);
    s->code = code, s->opdescs = descs, s->c = uniforms, s->i = ints;
    s->entrypoint = entry;
}

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static u32 op(u32 o, u32 desc, u32 dest, u32 s1, u32 s2) {
    PICAInstr i = {};
    i.opcode = o;
    i.fmt1.desc = desc, i.fmt1.dest = dest, i.fmt1.src1 = s1, i.fmt1.src2 = s2;
    return i.w;
}

// A point turned into a screen-facing quad: the usual particle shader.
static void bench(void) {
    memset(code, 0, sizeof code);
    descs[0].w = 0xf | 0x1b << 5 | 0x1b << 14;
    pc = 0;
    for (int i = 0; i < 4; i++) {
        code[pc++].w = op(PICA_MUL, 0, 16, 32 + 8 + i, 1); // r0 = corner * size
        code[pc++].w = op(PICA_ADD, 0, 16, 16, 0);
        for (int m = 0; m < 4; m++) {
            descs[1 + m].w = 8 >> m | 0x1b << 5 | 0x1b << 14;
            code[pc++].w = op(PICA_DP4, 1 + m, 0, 32 + m, 16);
        }
        code[pc++].w = op(PICA_MOV, 0, 1, 2, 0);
        code[pc++].w = op(PICA_MOV, 0, 2, 32 + 12 + i, 0);
        PICAInstr e = {.opcode = PICA_SETEMIT};
        e.fmt4.vtxid = i < 3 ? i : 0, e.fmt4.prim = i >= 2, e.fmt4.inv = i == 3;
        code[pc++] = e;
        code[pc++].opcode = PICA_EMIT;
    }
    code[pc++].opcode = PICA_END;
    double ms[2];
    for (int jit = 0; jit < 2; jit++) {
        ShaderUnit s;
        setup(&s, 0);
        s.outmap_mask = 7;
        GshFunc f = jit ? gshjit_get(&s, true) : pica_shader_exec;
        if (jit && f == pica_shader_exec) fail("bench program", 0, 0);
        double best = 1e9;
        for (int round = 0; round < 7; round++) {
            double t = now();
            for (int i = 0; i < 20000; i++) {
                if (i % 500 == 0) s.gsh.outvtx.size = 0;
                f(&s);
            }
            t = now() - t;
            if (t < best) best = t;
        }
        ms[jit] = best;
        Vec_free(s.gsh.outvtx);
    }
    printf("particle quads: interpreter %.0f ns, native %.0f ns each (%.1fx)\n",
           ms[0] * 50, ms[1] * 50, ms[0] / ms[1]);
}

int main(int argc, char** argv) {
    int rounds = argc > 1 ? atoi(argv[1]) : 6000, native = 0;
    u64 tris = 0;
    for (int round = 0; round < rounds; round++) {
        seed = round * 2654435761u + 1;
        for (int i = 0; i < 8; i++) rnd(2);
        memset(code, 0, sizeof code);
        for (int i = 0; i < SHADER_OPDESC_SIZE; i++) {
            descs[i].w = rnd(0x10000) << 16 | rnd(0x10000);
            if (rnd(2)) descs[i].destmask = 0xf;
            if (rnd(2)) descs[i].src1swizzle = 0x1b;
        }
        for (int i = 0; i < 96 * 4; i++) uniforms[i / 4][i % 4] = value();
        for (int i = 0; i < 4; i++) {
            ints[i][0] = rnd(5), ints[i][1] = rnd(256), ints[i][2] = rnd(256);
        }
        pc = nfuncs = 0;
        for (int i = rnd(4); i > 0; i--) {
            int at = pc;
            block(1 + rnd(6), true);
            put((PICAInstr) {.opcode = PICA_NOP});
            funcs[nfuncs][0] = at, funcs[nfuncs++][1] = pc - at;
        }
        int entry = pc;
        block(4 + rnd(24), false);
        emit();
        put((PICAInstr) {.opcode = PICA_END});

        ShaderUnit a, b;
        setup(&a, entry);
        for (int i = 0; i < 64; i++) a.r[i / 4][i % 4] = value();
        a.b = rnd(65536);
        a.outmap_mask = rnd(0x10000) & rnd(0x10000);
        b = a;
        GshFunc f = gshjit_get(&b, true);
        if (f == pica_shader_exec) continue;
        native++;
        int n = 8 * bits(a.outmap_mask) * 2;
        for (int p = 0; p < 24; p++) {
            for (int i = 0; i < 64; i++) a.v[i / 4][i % 4] = value();
            memcpy(b.v, a.v, sizeof a.v);
            pica_shader_exec(&a);
            f(&b);
            if (!same(a.o, b.o, sizeof a.o)) fail("output", round, p);
            if (!same(a.r, b.r, sizeof a.r)) fail("temporary", round, p);
            if (memcmp(a.a, b.a, 2) || a.al != b.al || memcmp(a.cmp, b.cmp, 2))
                fail("address or compare state", round, p);
            if (a.gsh.outvtx.size != b.gsh.outvtx.size) fail("count", round, p);
        }
        for (size_t i = 0; i < a.gsh.outvtx.size; i++) {
            if (!same(a.gsh.outvtx.d[i], b.gsh.outvtx.d[i], n)) fail("vertex", round, i);
        }
        tris += a.gsh.outvtx.size / 3;
        Vec_free(a.gsh.outvtx);
        Vec_free(b.gsh.outvtx);
    }
    printf("%d of %d programs native, %llu triangles match\n", native, rounds,
           (unsigned long long) tris);
    if (native < rounds * 9 / 10) return 1;

    // what the compiler does not cover must reach the interpreter
    static const u8 rest[] = {PICA_EX2, PICA_LG2, PICA_BREAK, PICA_BREAKC};
    for (int i = 0; i < 5; i++) {
        memset(code, 0, sizeof code);
        ShaderUnit s;
        setup(&s, 0);
        if (i < 4) code[0].opcode = rest[i], code[1].opcode = PICA_END;
        // i == 4: no END at all
        if (gshjit_get(&s, true) != pica_shader_exec) fail("fallback", i, 0);
    }
    bench();
}
