#include "etc1.h"
#include <time.h>
#if !defined(__aarch64__) || __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error This test needs little-endian ARM64 for the NEON path.
#endif

void reference(u32 w, u32 h, u64 (*src)[w / 8][2][2][2], u8 (*dst)[w][4]);

static u64 seed = 0x4398da5c17a4fb1eULL;
static u64 next_word(void) {
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return seed;
}

static void check(u32 w, u32 h, int rounds, int bench) {
    size_t n = w * h;
    u64 (*src)[w / 8][2][2][2] = malloc(n);
    u8 (*a)[w][4] = malloc(n * 4);
    u8 (*b)[w][4] = malloc(n * 4);
    if (!src || !a || !b) {
        perror("texture allocation");
        exit(1);
    }
    for (int i = 0; i < rounds; i++) {
        for (size_t k = 0; k < n / 8; k++)
            ((u64*)src)[k] = i == 0 ? 0 : i == 1 ? ~0ULL : next_word();
        reference(w, h, src, a);
        etc1a4_decompress_texture(w, h, src, b);
        if (memcmp(a, b, n * 4)) {
            fprintf(stderr, "mismatch %ux%u run %d\n", w, h, i);
            exit(1);
        }
    }
    if (bench) {
        clock_t start = clock();
        for (int j = 0; j < bench; j++) reference(w, h, src, a);
        clock_t mid = clock();
        for (int j = 0; j < bench; j++) etc1a4_decompress_texture(w, h, src, b);
        clock_t end = clock();
        double ms = 1000.0 / CLOCKS_PER_SEC / bench;
        printf("CPU ms per %ux%u scalar %.3f neon %.3f\n", w, h,
               (mid - start) * ms, (end - mid) * ms);
    }
    printf("%ux%u: %d textures matched\n", w, h, rounds);
    free(a);
    free(b);
    free(src);
}

int main(void) {
    check(8, 8, 4096, 0);
    check(16, 72, 512, 0);
    check(248, 8, 100, 0);
    check(128, 256, 100, 256);
    check(512, 512, 16, 32);
}
