// Every register, length and stride of a VFP short vector against the ARM manual's rules: a destination in the
// first bank makes the instruction a single one, a second operand there is one scalar for the whole vector, and the
// others go round within their bank of eight singles or four doubles.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;
typedef uint64_t u64;
typedef union {
    u32 w;
    struct {
        u32 crm : 4, c2 : 1, cp : 3, cpnum : 4, crd : 4, crn : 4, cpopc : 4, c1 : 4, cond : 4;
    } cp_data_proc;
} ArmInstr;
typedef struct {
    union {
        u32 w;
    } fpscr;
} ArmCore;

#include "vectors.inc"

enum { ADD, MLA, NEG, CPY, KINDS };
static struct {
    int d, n, m;
} did[8];
static int ndid;

static void exec_vfp_scalar(ArmCore* cpu, ArmInstr instr) {
    (void) cpu;
    int d = instr.cp_data_proc.crd, n = instr.cp_data_proc.crn, m = instr.cp_data_proc.crm;
    if (!(instr.cp_data_proc.cpnum & 1)) {
        d = d << 1 | (instr.cp_data_proc.cpopc >> 2 & 1);
        n = n << 1 | instr.cp_data_proc.cp >> 2;
        m = m << 1 | (instr.cp_data_proc.cp & 1);
    }
    did[ndid].d = d, did[ndid].n = n, did[ndid++].m = m;
}

static ArmInstr encode(bool dp, int kind, int d, int n, int m) {
    ArmInstr i = {0};
    u32 opc = kind == ADD ? 3 : kind == MLA ? 0 : 11, cp = kind >= NEG ? 2 : 0;
    if (kind >= NEG) n = dp ? kind == NEG : (kind == NEG) << 1;
    if (!dp) opc |= (d & 1) << 2, cp |= (m & 1) | (n & 1) << 2;
    i.cp_data_proc.cond = i.cp_data_proc.c1 = 14, i.cp_data_proc.cpnum = 10 + dp;
    i.cp_data_proc.crd = dp ? d : d >> 1, i.cp_data_proc.crn = dp ? n : n >> 1, i.cp_data_proc.crm = dp ? m : m >> 1;
    i.cp_data_proc.cpopc = opc, i.cp_data_proc.cp = cp;
    return i;
}

int main(void) {
    long cases = 0, wrong = 0;
    for (int dp = 0; dp < 2; dp++)
        for (int kind = 0; kind < KINDS; kind++)
            for (int len = 1; len <= 8; len++)
                for (int stride = 1; stride <= 2; stride++) {
                    int bank = dp ? 4 : 8, regs = dp ? 16 : 32;
                    if (len * stride > bank) continue; // unpredictable
                    ArmCore cpu = {.fpscr.w = (len - 1) << 16 | (stride == 2 ? 3 : 0) << 20};
                    for (int d = 0; d < regs; d++)
                        for (int n = 0; n < (kind >= NEG ? 1 : regs); n++)
                            for (int m = 0; m < regs; m++) {
                                ndid = 0;
                                exec_vfp_data_proc(&cpu, encode(dp, kind, d, n, m));
                                bool ok = ndid == (d < bank ? 1 : len);
                                for (int i = 0; i < ndid; i++) {
                                    int by = i * stride;
                                    ok &= did[i].d == d / bank * bank + (d + by) % bank;
                                    ok &= kind >= NEG || did[i].n == n / bank * bank + (n + by) % bank;
                                    ok &= did[i].m == (m < bank ? m : m / bank * bank + (m + by) % bank);
                                }
                                cases++;
                                if (!ok && !wrong++) printf("dp %d kind %d len %d stride %d: %d %d %d\n", dp, kind, len, stride, d, n, m);
                            }
                }
    // compares and conversions are single whatever the length
    ArmCore cpu = {.fpscr.w = 3 << 16};
    for (u32 crn = 4; crn < 14; crn++) {
        ArmInstr i = encode(true, NEG, 8, 0, 8);
        i.cp_data_proc.crn = crn;
        ndid = 0;
        exec_vfp_data_proc(&cpu, i);
        wrong += ndid != 1;
    }
    printf("%ld vectors, %ld wrong\n", cases, wrong);
    return wrong != 0;
}
