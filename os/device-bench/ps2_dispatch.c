// Isolated ARM64 dispatcher data-path check. Feed aligned guest PCs from
// the profiler on stdin. Synthetic slots hold integers, never code addresses.
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#define RAM_BYTES (1u << 25)
static uint64_t ram[RAM_BYTES / 4], other[16384];
static uintptr_t lut[65536];
static uint32_t trace[4096];
static unsigned count;

static inline uint64_t lookup(uint32_t pc, int direct) {
    uintptr_t slot;
    if (direct && !(pc >> 25))
        slot = (uintptr_t)ram;
    else
        slot = lut[pc >> 16];
    return *(volatile uint64_t *)(slot + (uintptr_t)pc * 2);
}

static int check(uint32_t pc) {
    return lookup(pc, 0) == lookup(pc, 1);
}

static uint64_t nanos(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

static inline __attribute__((always_inline)) uint64_t replay(int direct) {
    uint64_t total = 0;
    for (unsigned i = 0; i < 200000; i++)
        for (unsigned j = 0; j < count; j++)
            total += lookup(trace[j], direct);
    return total;
}

int main(void) {
    unsigned low = 0;
    uint32_t pc;
    while (scanf("%x", &pc) == 1) {
        if ((pc & 3) || count == 4096) return 2;
        trace[count++] = pc;
        low += pc < RAM_BYTES;
    }
    if (!count) return 2;
    for (unsigned p = 0; p < 65536; p++) {
        unsigned bank = p >> 12;
        int mapped = (0x3d0du >> bank & 1) && (p & 4095) < 512;
        uintptr_t page = mapped ? (uintptr_t)ram + ((p & 511u) << 17) : (uintptr_t)other;
        lut[p] = page - ((uintptr_t)p << 17);
    }
    for (unsigned i = 0; i < RAM_BYTES / 4; i++) ram[i] = i + 1;
    for (unsigned p = 0; p < 65536; p++)
        if (!check(p << 16) || !check((p << 16) | 65532)) return 3;
    for (pc = 0; pc < RAM_BYTES; pc += 4)
        if (!check(pc) || lookup(pc, 1) != pc / 4 + 1) return 4;
    for (unsigned i = 0; i < count; i++)
        if (!check(trace[i])) return 5;
    printf("All low RAM slots and page endpoints agree. %u/%u low addresses\n", low, count);
    uint64_t ref = 0;
    for (unsigned i = 0; i < 8; i++) {
        int direct = (i ^ (i >> 1)) & 1;
        uint64_t begin = nanos();
        uint64_t sum = direct ? replay(1) : replay(0);
        uint64_t elapsed = nanos() - begin;
        if (i && sum != ref) return 6;
        ref = sum;
        printf("%s %.3f ns/lookup\n", direct ? "direct" : "table", elapsed / (200000.0 * count));
    }
    return 0;
}
