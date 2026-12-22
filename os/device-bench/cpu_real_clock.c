#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

int main(void) {
    // dependent adds: one cycle each, so the rate is the real core clock
    unsigned long x = 1, n = 400000000UL;
    double t = now();
    __asm__ volatile(
        "1: add %0,%0,#1\n add %0,%0,#1\n add %0,%0,#1\n add %0,%0,#1\n add %0,%0,#1\n add %0,%0,#1\n add %0,%0,#1\n add %0,%0,#1\n subs %1,%1,#8\n b.ne 1b"
        : "+r"(x), "+r"(n)::"cc");
    double c = now() - t;
    size_t N = 32u << 20, m = N / 64;
    char* b = malloc(N);
    unsigned* p = malloc(m * 4);
    for (size_t i = 0; i < m; i++) {
        p[i] = i;
    }
    unsigned s = 1;
    for (size_t i = m - 1; i; i--) {
        s = s * 1103515245u + 12345u;
        size_t j = (s >> 8) % i;
        unsigned q = p[i];
        p[i] = p[j];
        p[j] = q;
    }
    memset(b, 0, N);
    for (size_t i = 0; i < m; i++) {
        *(unsigned*)(b + i * 64) = p[i];
    }
    unsigned k = 0;
    t = now();
    for (int i = 0; i < 4000000; i++) {
        k = *(volatile unsigned*)(b + (size_t)k * 64);
    }
    double l = now() - t;
    char* d = malloc(N);
    memset(d, 1, N);
    t = now();
    for (int i = 0; i < 16; i++) {
        memcpy(d, b, N);
        __asm__ volatile("" ::"r"(d) : "memory");
    }
    double w = now() - t;
    printf("real clock ~%.2f GHz (upper bound of adds/s), memory latency %.0f ns, copy %.2f GB/s %u\n", 0.4 / c,
           l / 4e6 * 1e9, 16 * N / w / 1e9, k & 1);
}
