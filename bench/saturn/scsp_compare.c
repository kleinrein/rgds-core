/* Runs the sound chip's mixer of two builds of the Saturn core over the same random voices and compares all they leave.
 *
 *   scsp_compare OLD.so NEW.so [SEEDS]
 *
 * Both need generate_sample, new_scsp, new_scsp_reset, scsp_dsp and SoundRam to be visible (the core's are). Registers
 * change between samples as a game changes them. */
#include <dlfcn.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* struct SlotRegs, SlotState, Slot and Scsp of scsp.c */
struct Regs {
    uint8_t kx, kb, sbctl, ssctl, lpctl, pcm8b;
    uint32_t sa;
    uint16_t lsa, lea;
    uint8_t d2r, d1r, hold, ar, unknown1, ls, krs, dl, rr, unknown2, si, sd;
    uint16_t tl;
    uint8_t mdl, mdxsl, mdysl, unknown3, oct, unknown4;
    uint16_t fns;
    uint8_t re, lfof, plfows, plfos, alfows, alfos, unknown5, isel, imxl, disdl, dipan, efsdl, efpan;
};

struct State {
    uint16_t wave;
    int backwards, envelope;
    int16_t output;
    uint16_t attenuation;
    int step_count;
    uint32_t sample_counter, envelope_steps_taken;
    int32_t waveform_phase_value, sample_offset;
    uint32_t address_pointer, lfo_counter, lfo_pos;
    int num, is_muted;
};

struct Slot {
    struct Regs regs;
    struct State state;
};

struct Scsp {
    uint16_t stack[64];
    struct Slot slots[32];
    int debug_mode;
};

/* ScspDsp of scspdsp.h */
struct Dsp {
    uint16_t coef[64], madrs[32];
    uint64_t mpro[128];
    int32_t temp[128], mems[32], mixs[16];
    int16_t efreg[16], exts[2];
    uint32_t mdec_ct;
    int32_t inputs, b, x;
    int16_t y;
    int32_t acc, shifted, y_reg;
    uint16_t frc_reg, adrs_reg;
    int32_t mul_out;
    uint32_t mrd_value;
    int rbl, rbp, need_read, need_nofl;
    uint32_t io_addr;
    int need_write;
    uint16_t write_data;
    int updated, last_step;
    int64_t product;
    uint32_t read_value, write_value;
    int read_pending, write_pending;
    uint32_t shift_reg;
};

typedef void Generate(struct Scsp*, int, int, int16_t*, int16_t*, int, int16_t, int16_t);
static unsigned long state;

static unsigned r(unsigned n) {
    state = state * 6364136223846793005ul + 1442695040888963407ul;
    return (state >> 33) % n;
}

static void voice(struct Slot* s, int modulate) {
    struct Regs* g = &s->regs;
    g->lpctl = r(4);
    g->pcm8b = r(2);
    g->sa = r(0x80000);
    g->lsa = r(300);
    g->lea = r(4) ? g->lsa + r(3000) : r(0x10000);
    g->d2r = r(32);
    g->d1r = r(32);
    g->ar = r(32);
    g->rr = r(32);
    g->krs = r(16);
    g->dl = r(32);
    g->tl = r(256);
    g->mdl = modulate && r(2) ? r(16) : 0;
    g->mdxsl = r(64);
    g->mdysl = r(64);
    g->oct = r(16);
    g->fns = r(1024);
    g->lfof = r(32);
    g->plfows = r(4);
    g->plfos = r(8);
    g->alfows = r(4);
    g->alfos = r(8);
    g->isel = r(16);
    g->imxl = r(8);
    g->disdl = r(8);
    g->dipan = r(32);
    g->efsdl = r(8);
    g->efpan = r(32);
    if (r(3)) { /* a new note */
        s->state.envelope = r(4);
        s->state.attenuation = r(3) ? 0x280 : r(0x400);
        s->state.sample_counter = r(5) ? 0 : r(10000);
        s->state.step_count = 0;
        s->state.sample_offset = 0;
        s->state.envelope_steps_taken = 0;
        s->state.backwards = 0;
    }
}

int main(int argc, char** argv) {
    void* core[2];
    Generate* run[2];
    uint8_t* ram[2];
    struct Dsp* dsp[2];
    static struct Scsp chip[2];
    for (int c = 0; c < 2; c++) {
        if (!(core[c] = dlopen(argv[1 + c], RTLD_NOW | RTLD_LOCAL))) {
            return puts(dlerror()), 2;
        }
        run[c] = (Generate*)dlsym(core[c], "generate_sample");
        void (*reset)(struct Scsp*) = (void (*)(struct Scsp*))dlsym(core[c], "new_scsp_reset");
        dsp[c] = dlsym(core[c], "scsp_dsp");
        uint8_t** sound = (uint8_t**)dlsym(core[c], "SoundRam");
        if (!run[c] || !reset || !dsp[c] || !sound) {
            return puts("a symbol is missing"), 2;
        }
        ram[c] = *sound = calloc(1, 0x80010);
        srand(1);
        reset(&chip[c]);
    }
    const int seeds = argc > 3 ? atoi(argv[3]) : 200;
    long loud = 0, samples = 0;
    for (int seed = 1; seed <= seeds; seed++) {
        state = seed * 7919ul;
        for (int i = 0; i < 0x80000; i++) {
            ram[0][i] = r(256);
        }
        memcpy(ram[1], ram[0], 0x80000);
        for (int i = 0; i < 64; i++) {
            dsp[0]->coef[i] = r(0x2000);
        }
        for (int i = 0; i < 32; i++) {
            dsp[0]->madrs[i] = r(0x10000);
        }
        const int steps = r(4) ? r(129) : 0;
        for (int i = 0; i < 128; i++) {
            dsp[0]->mpro[i] = i >= steps || r(8) == 0 ? 0
                                                      : (uint64_t)r(0x10000) << 48 | (uint64_t)r(0x10000) << 32 |
                                                            (uint64_t)r(0x10000) << 16 | r(0x10000);
        }
        dsp[0]->updated = 1;
        *dsp[1] = *dsp[0];
        const int modulate = seed & 1, voices = seed % 3 ? 32 : 6;
        for (int i = 0; i < voices; i++) {
            voice(&chip[0].slots[r(32)], modulate);
        }
        for (int sample = 0; sample < 1500; sample++) {
            if (r(20) == 0) {
                voice(&chip[0].slots[r(32)], modulate);
            }
            if (r(500) == 0) { /* another step, or another program a word at a time */
                const int at = r(128), n = r(2) ? 1 : r(20);
                for (int c = 0; c < 2; c++) {
                    for (int i = at; i < at + n && i < 128; i++) {
                        dsp[c]->mpro[i] = i * 0x9E3779B97F4A7C15ul ^ state;
                    }
                    dsp[c]->updated = 1;
                }
            }
            if (r(100) == 0) {
                for (int c = 0; c < 2; c++) {
                    dsp[c]->coef[state >> 40 & 63] = state >> 50 & 0x1FFF,
                                               dsp[c]->madrs[state >> 40 & 31] = state >> 45;
                }
            }
            memcpy(&chip[1].slots, &chip[0].slots,
                   sizeof chip[0].slots); /* a game's writes; the state is the same or we stopped */
            int16_t out[2][2];
            const int mvol = r(16), rbl = r(4);
            const int16_t cd = r(65536);
            for (int c = 0; c < 2; c++) {
                run[c](&chip[c], 0x10, rbl, &out[c][0], &out[c][1], mvol, cd, -cd);
            }
            for (int c = 0; c < 2; c++) { /* an address nothing waits for */
                if (!dsp[c]->read_pending && !dsp[c]->write_pending) {
                    dsp[c]->io_addr = 0;
                }
            }
            samples++;
            loud += out[0][0] != 0;
            if (memcmp(out[0], out[1], 4) || memcmp(&chip[0], &chip[1], sizeof chip[0]) ||
                memcmp(dsp[0], dsp[1], sizeof *dsp[0])) {
                printf("seed %d sample %d: %d,%d and %d,%d\n", seed, sample, out[0][0], out[0][1], out[1][0],
                       out[1][1]);
                for (size_t i = 0; i < sizeof chip[0]; i++) {
                    if (((char*)&chip[0])[i] != ((char*)&chip[1])[i]) {
                        return printf("the voices, byte %zu\n", i), 1;
                    }
                }
                for (size_t i = 0; i < sizeof *dsp[0]; i += 2) {
                    if (memcmp((char*)dsp[0] + i, (char*)dsp[1] + i, 2)) {
                        printf("the effects, byte %zu: %04x %04x\n", i, *(uint16_t*)((char*)dsp[0] + i),
                               *(uint16_t*)((char*)dsp[1] + i));
                    }
                }
                printf("(read_value is at %zu, io_addr at %zu, last_step %d)\n", offsetof(struct Dsp, read_value),
                       offsetof(struct Dsp, io_addr), dsp[0]->last_step);
                return 1;
            }
        }
        if (memcmp(ram[0], ram[1], 0x80000)) {
            return printf("seed %d: sound RAM\n", seed), 1;
        }
    }
    printf("%d seeds, %ld samples, %ld of them not silent: all the same\n", seeds, samples, loud);
    return 0;
}
