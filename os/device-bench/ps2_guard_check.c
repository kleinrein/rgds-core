// AArch64 differential test. Timings include the same call and loop overhead.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

typedef float operation(float, float);
extern operation baseline_add, baseline_sub, select_add, select_sub;

static uint32_t random_word(void) {
    static uint32_t x = 123456789;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return x;
}

static float value(uint32_t x) {
    float f;
    memcpy(&f, &x, sizeof f);
    return f;
}

static uint32_t bits(float f) {
    uint32_t x;
    memcpy(&x, &f, sizeof x);
    return x;
}

static int check(void) {
    const uint32_t edge[] = {0, 1, 0x7fffff, 0x400000};
    unsigned count = 0;
    for (unsigned i = 0; i < 512; i++)
    for (unsigned j = 0; j < 512; j++)
    for (unsigned k = 0; k < 20; k++) {
        uint32_t a = (i << 23) | (k < 16 ? edge[k/4] : random_word() & 0x7fffff);
        uint32_t b = (j << 23) | (k < 16 ? edge[k%4] : random_word() & 0x7fffff);
        float x = value(a), y = value(b);
        if (bits(baseline_add(x,y)) != bits(select_add(x,y)) ||
            bits(baseline_sub(x,y)) != bits(select_sub(x,y))) {
            printf("mismatch %08x %08x\n", a, b);
            return 1;
        }
        count += 2;
    }
    printf("%u matching results\n", count);
    return 0;
}

static uint64_t now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000ULL + t.tv_nsec;
}

enum { N = 4096, LOOPS = 256 };
static float a[N], b[N];
static double measure(operation *fn, uint32_t *sum) {
    uint32_t s = 0;
    uint64_t start = now();
    for (int n = 0; n < LOOPS; n++)
        for (int i = 0; i < N; i++)
            s += bits(fn(a[i], b[i]));
    uint64_t elapsed = now() - start;
    *sum = s;
    return (double)elapsed / (N * LOOPS);
}

static int bench(int gap) {
    for (int i = 0; i < N; i++) {
        int d = (int)(random_word() % (2*gap+1)) - gap;
        a[i] = value((127u << 23) | (random_word() & 0x807fffff));
        b[i] = value(((127u+d) << 23) | (random_word() & 0x807fffff));
    }
    double ns[2] = {0};
    uint32_t sum[2];
    for (int r = 0; r < 8; r++) {
        int idx = (r ^ (r >> 1)) & 1;
        ns[idx] += measure(idx ? select_add : baseline_add, &sum[idx]);
    }
    printf("gap +/-%d baseline %.2f select %.2f ns/add checksum %08x %08x\n",
           gap, ns[0]/4, ns[1]/4, sum[0], sum[1]);
    return sum[0] != sum[1];
}

static void set_fpcr(uint64_t x) {
    __asm__ volatile("msr fpcr,%0\nisb" :: "r"(x) : "memory");
}

int main(void) {
    uint64_t saved;
    __asm__ volatile("mrs %0,fpcr" : "=r"(saved));
    set_fpcr(0);
    int failed = check();
    set_fpcr((3u << 22) | (1u << 24)); // toward zero, flush subnormals
    failed = failed || check() || bench(1) || bench(8) || bench(30) || bench(100);
    set_fpcr(saved);
    return failed;
}
