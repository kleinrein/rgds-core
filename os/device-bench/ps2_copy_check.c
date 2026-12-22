#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static unsigned char src[1<<21], dst[1<<21];
static uint64_t now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000ull + t.tv_nsec;
}

int main(void) {
    Dl_info info;
    if (!dladdr((void *)memcpy, &info)) return 1;
    printf("memcpy from %s\n", info.dli_fname);
    uint32_t x = 1234;
    for (size_t i = 0; i < sizeof src; i++) {
        x = x * 1664525 + 1013904223;
        src[i] = x >> 24;
    }
    for (int n = 0; n <= 8192; n++)
        for (int j = 0; j < 16; j++) {
            unsigned char *p = dst + 16 + j;
            unsigned char *q = src + ((n + j*7) % 16);
            memset(dst, 0x5a, n+48);
            if (memcpy(p,q,n) != p || memcmp(p,q,n)) return 2;
            for (int k = 0; k < 16; k++)
                if (p[k-16] != 0x5a || p[n+k] != 0x5a) return 3;
        }
    puts("131088 copy checks passed");
    for (int n = 256; n <= 32768; n*=4) {
        uint64_t start = now();
        for (int j = 0; j < 32; j++)
            for (unsigned i = 0; i < sizeof src; i+=n)
                memcpy(dst+i, src+i, n);
        printf("%d bytes %.2f GB/s\n", n, 32.0*sizeof src/(now()-start));
        if (memcmp(src,dst,sizeof src)) return 4;
    }
}
