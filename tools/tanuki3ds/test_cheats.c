// The engine around rgds_cheats.c, as far as it looks: guest memory with holes, page rights, buttons and a title.
// A page the machine must not touch has no memory behind it, so a stray access ends the test.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
#define BIT(n) (1u << (n))
#define MASK(n) (BIT(n) - 1)
#define countof(a) (sizeof a / sizeof *a)
#define FPS 60

enum {
    PERM_R = 1,
    PERM_W = 2,
    PERM_X = 4
};

typedef struct {
    u32 paddr;
    u16 perm, state;
} PageEntry;

typedef struct {
    struct {
        u32 btns;
    } pad;

    struct {
        u64 idx;

        struct {
            u16 x, y;
            u32 pressed;
        } entries[8];
    } touch;
} HIDSharedMem;

typedef struct {
    int cpu;
    u8* virtmem;

    struct {
        PageEntry* ptab[1024];
    } process;

    struct {
        struct {
            struct {
                u32 paddr;
            } sharedmem;
        } hid;
    } services;

    struct {
        u64 now;
    } sched;
} E3DS;

static struct {
    char *romfile, *romfilenodir, *romfilenoext;
    E3DS system;
} ctremu;

static HIDSharedMem pad;
#define PTR(a) ((void*)(s->virtmem + (a)))
#define PPTR(a) ((void*)&pad)

static bool jit_addr_mapped(u32 addr) {
    PageEntry* l2 = ctremu.system.process.ptab[addr >> 22];
    return l2 && l2[addr >> 12 & MASK(10)].state;
}

static struct {
    int calls;
    u32 start, len;
} dropped;

static void jit_invalidate_range(int* cpu, u32 start, u32 len) {
    assert(!(start & 4095) && len);
    dropped.calls++;
    dropped.start = start;
    dropped.len = len;
}

enum {
    TEXT = 0x100000,
    RODATA = 0x104000,
    DATA = 0x108000,
    DATA_END = 0x110000,
    HEAP = 0x8000000,
    HEAP_END = 0x8010000
};

static u8 code[DATA_END - TEXT];
static u64 title = 0x0004000000030700;
static bool session;

static u64 content_title(void) {
    return title;
}

static bool wireless_session(void) {
    return session;
}

static int code_reads, program_frees;

static void content_program_free(void) {
    program_frees++;
}

static bool content_code_read(u32 addr, void* out, u32 size) {
    if (addr < TEXT || addr + size > DATA_END) {
        return false;
    }
    code_reads++;
    memcpy(out, &code[addr - TEXT], size);
    return true;
}

#include "rgds_cheats.c"

static E3DS* s = &ctremu.system;

static void map(u32 from, u32 to, u32 perm, bool real) {
    for (u32 a = from; a < to; a += 4096) {
        PageEntry** l2 = &s->process.ptab[a >> 22];
        if (!*l2) {
            *l2 = calloc(1024, sizeof **l2);
        }
        (*l2)[a >> 12 & MASK(10)] = (PageEntry){.perm = perm, .state = 1};
    }
    if (real) {
        assert(!mprotect(s->virtmem + from, to - from, PROT_READ | PROT_WRITE));
    }
}

static void fresh(void) {
    for (u32 i = 0; i < sizeof code; i++) {
        code[i] = i * 7 + (i >> 8);
    }
    memcpy(s->virtmem + TEXT, code, sizeof code);
    memset(s->virtmem + HEAP, 0, HEAP_END - HEAP);
}

static u32 at(u32 addr) {
    u32 v;
    memcpy(&v, s->virtmem + addr, 4);
    return v;
}

static void put(u32 addr, u32 v) {
    memcpy(s->virtmem + addr, &v, 4);
}

static u32 keys;
static u16 touch_x, touch_y;
static int steps_left;

// One cheat, one pass
static bool run(const char* text) {
    CheatList l = {};
    cheat_parse(&l, text, strlen(text), true, 10);
    assert(l.n == 1 && l.d->usable);
    CheatMachine m = {s, page_mapped, peek, poke, keys, {touch_x, touch_y}, STEPS_FRAME, false};
    bool wrote = cheat_run(l.d, &m);
    steps_left = m.steps;
    return wrote;
}

static void machine(void) {
    fresh();
    // writes
    assert(run("[a]\n08000010 11223344") && at(HEAP + 16) == 0x11223344);
    assert(!run("[a]\n08000010 11223344")); // nothing to change
    assert(run("[a]\n18000010 FFFFAABB") && at(HEAP + 16) == 0x1122aabb);
    assert(run("[a]\n28000010 FFFFFFCC") && at(HEAP + 16) == 0x1122aacc);

    // conditions: the memory against the code's value, unsigned
    static const struct {
        const char* line;
        bool is;
    } tests[] = {
        {"38000010 80000001", true},  {"38000010 80000000", false}, {"48000010 7FFFFFFF", true},
        {"48000010 80000000", false}, {"58000010 80000000", true},  {"58000010 80000001", false},
        {"68000010 80000001", true},  {"68000010 80000000", false}, {"78000020 00001235", true},
        {"78000020 00001234", false}, {"88000020 00001233", true},  {"88000020 00001234", false},
        {"98000020 00001234", true},  {"98000020 00001235", false}, {"A8000020 00001235", true},
        {"A8000020 00001234", false}, {"98000020 FF000034", true},  {"98000020 00FF1200", true},
        {"98000020 FF001234", false}, {"DD000000 00000003", true},  {"DD000000 00000001", true},
        {"DD000000 00000005", false}, {"DD000000 00000000", true},  {"DE000000 00640050", true},
        {"DE000000 00630050", false}, {"DE000000 00700065", false}, {"DE000001 00C800C8", true},
        {"DE000001 00C70000", false},
    };

    keys = 3;
    touch_x = 100;
    touch_y = 200;
    for (unsigned i = 0; i < countof(tests); i++) {
        put(HEAP + 16, 0x80000000);
        put(HEAP + 32, 0xffff1234);
        put(HEAP, 0);
        put(HEAP + 4, 0);
        char text[200];
        snprintf(text, sizeof text, "[a]\n%s\n08000000 00000001\nD0000000 00000000\n08000004 00000001", tests[i].line);
        run(text);
        if (at(HEAP) != tests[i].is || at(HEAP + 4) != 1) {
            printf("%s\n", tests[i].line);
            abort();
        }
    }
    // a true condition inside a false one stays skipped, and each D0 closes one
    fresh();
    run("[a]\n58000000 00000001\n58000000 00000000\n08000004 00000001\nD0000000 00000000\n08000008 00000001\n"
        "D0000000 00000000\n0800000C 00000001");
    assert(!at(HEAP + 4) && !at(HEAP + 8) && at(HEAP + 12) == 1);
    // D2 closes all of them and clears both registers
    put(HEAP + 16, 1);
    run("[a]\nD3000000 00000100\nD5000000 00000007\n58000000 00000001\n58000000 00000001\nD2000000 00000000\n"
        "D6000000 08000010\n08000014 00000009");
    assert(at(HEAP + 16) == 0 && at(HEAP + 24) == 9);
    // offset: set, added, from memory (itself at the offset)
    put(HEAP + 0x40, HEAP + 0x100);
    run("[a]\nD3000000 08000000\nB0000040 00000000\n00000004 0000ABCD\nDC000000 00000010\n00000004 0000ABCE");
    assert(at(HEAP + 0x104) == 0xabcd && at(HEAP + 0x114) == 0xabce);
    // data: 32, 16 and 8 bits, each store steps the offset, loads do not
    fresh();
    put(HEAP + 0x40, 0x89abcdef);
    run("[a]\nD9000000 08000040\nD4000000 00000001\nD6000000 08000000\nD7000000 08000000\nD8000000 08000000\n"
        "08000000 0000005A");
    assert(at(HEAP) == 0x89abcdf0 && at(HEAP + 4) == 0x5af0cdf0 && !at(HEAP + 8));
    fresh();
    put(HEAP + 0x40, 0x89abcdef);
    run("[a]\nDA000000 08000040\nD6000000 08000000\nD3000000 00000000\nDB000000 08000040\nD6000000 08000010");
    assert(at(HEAP) == 0xcdef && at(HEAP + 16) == 0xef);
    // loops: exactly N passes, the conditions inside do not leak out, D0 and D2 can end one too
    static const char* ends[] = {"D1000000 00000000", "D0000000 00000000", "D2000000 00000000"};
    for (int i = 0; i < 3; i++) {
        char text[300];
        fresh();
        snprintf(text, sizeof text,
                 "[a]\nD5000000 00000001\nC0000000 00000003\nD6000000 08000000\n%s\n"
                 "18000040 00000001",
                 ends[i]);
        run(text);
        assert(at(HEAP) == 1 && at(HEAP + 4) == 1 && at(HEAP + 8) == 1 && !at(HEAP + 12));
        // D2 also clears the offset
        assert(at(HEAP + (i == 2 ? 0x40 : 0x4c)) == 1);
    }
    fresh();
    put(HEAP + 4, 5);
    run("[a]\nC0000000 00000003\n58000000 00000000\n08000000 00000009\nDC000000 00000004\nD1000000 00000000");
    assert(at(HEAP) == 9 && at(HEAP + 4) == 5 && !at(HEAP + 8));
    fresh();
    run("[a]\n58000000 00000001\nC0000000 00000003\n08000000 00000009\nD0000000 00000000\nD0000000 00000000\n"
        "08000004 00000001");
    assert(!at(HEAP) && at(HEAP + 4) == 1);
    // E: any length, the bytes of a line in order, and its lines are never codes, skipped or not
    fresh();
    run("[a]\nE8000000 0000000B\n04030201 08070605\n000B0A09 00000000\n08000020 00000001");
    for (int i = 0; i < 12; i++) {
        assert(s->virtmem[HEAP + i] == (i < 11 ? i + 1 : 0));
    }
    assert(at(HEAP + 32) == 1);
    run("[a]\n58000000 00000000\nE8000040 00000008\n08000060 00000001\nD0000000 00000000\n08000024 00000001");
    assert(!at(HEAP + 0x40) && !at(HEAP + 0x60) && at(HEAP + 36) == 1);
    // nothing is kept between passes
    fresh();
    run("[a]\n08000000 00000001\nDC000000 00000004");
    run("[a]\n08000000 00000002");
    assert(at(HEAP) == 2 && !at(HEAP + 4));
}

static void hostile(void) {
    fresh();
    // no such address: the cheat stops there, before and after a page's end
    assert(!run("[a]\n00000000 00000001\n08000000 00000001") && !at(HEAP));
    assert(!run("[a]\nB0000000 00000000\n08000000 00000001") && !at(HEAP));
    assert(!run("[a]\n0800FFFE 00000001"));
    assert(run("[a]\n0800FFFC 00000001"));
    assert(!run("[a]\nE800FFF8 00000010\n01010101 01010101\n01010101 01010101"));
    // the kernel's pages are mapped, and still out of reach by any sum
    assert(!run("[a]\nD3000000 1FF80000\n00000000 00000001"));
    assert(run("[a]\nD3000000 1FF7FFFC\n00000000 00000001"));
    assert(!run("[a]\nD3000000 1FF7FFFE\n00000000 00000001"));
    assert(!run("[a]\nD3000000 FFFFFFFF\n00000000 00000001"));
    assert(!run("[a]\nD5000000 00000001\nD3000000 FFFFFFFE\nD6000000 00000000"));
    // endless loops, also one whose body is a patch
    run("[a]\nC0000000 FFFFFFFF\nD1000000 00000000");
    assert(steps_left == 0);
    run("[a]\nC0000000 FFFFFFFF\n28000000 00000001\nDC000000 00000001\nD1000000 00000000");
    assert(steps_left > 0 && s->virtmem[HEAP_END - 1] == 1);
    // lines nobody wrote on purpose, from a fixed seed
    srand(1);
    static char text[8000];
    CheatMachine m = {s, page_mapped, peek, poke, 3, {1, 2}, 0, false};
    int ran = 0;
    for (int i = 0; i < 200000; i++) {
        int n = snprintf(text, sizeof text, "[a]\n");
        for (int j = rand() % 12; j >= 0; j--) {
            static const u32 base[] = {0, TEXT, HEAP, HEAP_END - 8, 0x1ff7fff0, 0xc0000000};
            static const u32 top[] = {0xc0000000, 0xd0000000, 0xd1000000, 0xd2000000, 0xd3000000, 0xd4000000,
                                      0xd5000000, 0xd6000000, 0xd7000000, 0xd8000000, 0xd9000000, 0xda000000,
                                      0xdb000000, 0xdc000000, 0xdd000000, 0xde000000};
            u32 v = base[rand() % 6] + rand() % 32;
            u32 a = rand() % 2 ? top[rand() % 16] : (u32)(rand() % 15) << 28 | (v & 0xfffffff);
            if (a >> 28 == 0xe) {
                v = rand() % 20;
            }
            if (a >> 24 >= 0xd0 && a >> 24 <= 0xd2) {
                v = 0;
            }
            n += snprintf(text + n, sizeof text - n, "%08X %08X\n", a, v);
        }
        CheatList l = {};
        cheat_parse(&l, text, n, true, 1);
        if (l.d->usable) {
            ran++;
            m.steps = 2000;
            m.undo = i & 1;
            m.write = m.undo ? restore : poke;
            cheat_run(l.d, &m);
            assert(m.steps > -8);
        }
        free(l.d->name), free(l.d->about), free(l.d->code), free(l.d);
    }
    printf("%d random codes stayed inside\n", ran);
    g.dirty = g.dirty_end = 0;
}

static void reader(void) {
    CheatList l = {};
    const char* text = "\xef\xbb\xbf"
                       "08000000 00000001\r\n# nobody\r\n[One [v1.0]]\r\n* Hold L\r\n"
                       "08000000\t0000000a\r\n#  and wait\r\n\r\n  0800000B 00000001  \r\n"
                       "[Bad]\n08000000 0000001\n08000000 00000001\n[Heading]\n[Last\n28000000 00000001";
    cheat_parse(&l, text, strlen(text), false, 100);
    assert(l.n == 4 && !strcmp(l.d[0].name, "One [v1.0]") && !strcmp(l.d[0].about, "Hold L and wait"));
    assert(l.d[0].usable && l.d[0].lines == 2 && l.d[0].code[0].b == 10 && !l.d[0].own);
    assert(!l.d[1].usable && !l.d[2].usable && l.d[3].usable && !strcmp(l.d[3].name, "Last"));
    // FNV-1a 32 of "Last\n28000000 00000001"
    u32 h = 0x811c9dc5;
    for (const char* p = "Last\n28000000 00000001"; *p; p++) {
        h = (h ^ (u8)*p) * 0x01000193;
    }
    assert(l.d[3].hash == h);
    static const char* bad[] = {"F0000000 00000001",  "C1000000 00000001", "C2000000 00000001", "DF000000 00000001",
                                "D3000001 00000000",  "D5000002 00000000", "DE000002 00000000", "D0000000 00000001",
                                "D2000000 00000001",  "E8000000 00001001", "E8000000 00000001", "E8000000 FFFFFFFF",
                                "08000000 000000001", "08000000-00000001", "G8000000 00000001"};
    for (unsigned i = 0; i < countof(bad); i++) {
        char one[100];
        l = (CheatList){};
        snprintf(one, sizeof one, "[a]\n08000000 00000001\n%s\n[b]\n08000000 00000001", bad[i]);
        cheat_parse(&l, one, strlen(one), true, 100);
        assert(l.n == 2 && l.d[1].usable);
        if (l.d[0].usable) {
            puts(bad[i]), abort();
        }
    }
    l = (CheatList){};
    cheat_parse(&l, "[a]\n[b]\n[c]\n", 12, true, 2);
    assert(l.n == 2);
    cheat_parse(&l, "", 0, true, 2);
    cheat_parse(&l, "[", 1, true, 2);
    assert(l.n == 3 && !*l.d[2].name);
}

static char dir[600];

static char* path(const char* name) {
    static char p[4][700];
    static int n;
    return snprintf(p[++n & 3], 700, "%s/%s", dir, name), p[n & 3];
}

static void file(const char* name, const char* text) {
    FILE* f = fopen(path(name), "wb");
    assert(f && fputs(text, f) >= 0 && !fclose(f));
}

static const char* contents(const char* name) {
    static char text[4000];
    FILE* f = fopen(path(name), "rb");
    if (!f) {
        return nullptr;
    }
    text[fread(text, 1, sizeof text - 1, f)] = 0;
    fclose(f);
    return text;
}

// The engine again, in the state the last one left on the card
static void start(void) {
    memset(&g, 0, sizeof g);
    dropped.calls = 0;
    cheats_open(s);
}

static int state(int i) {
    const char *name, *about;
    int group, on = 9;
    return cheats_entry(i, &name, &about, &group, &on) ? on : 9;
}

static void files(void) {
    fresh();
    setenv("RGDS_CHEAT_DIR", path("player/cheats/3ds"), 1);
    setenv("RGDS_CHEAT_SHARED", path("owner"), 1);
    mkdir(path("owner"), 0755);
    ctremu.romfile = strdup(path("Game.3ds"));
    ctremu.romfilenodir = strrchr(ctremu.romfile, '/') + 1;
    ctremu.romfilenoext = "Game";

    // where the player's own codes are, the last of these places first
    start();
    assert(!cheats_count() && !cheats_group_count() && !cheats_set(s, 0, true) && state(0) == 9);
    file("owner/Game.txt", "[owner rom]\n08000000 00000001");
    start();
    assert(cheats_count() == 1 && !strcmp(g.list.d->name, "owner rom"));
    file("owner/0004000000030700.txt", "[owner id]\n08000000 00000001");
    start();
    assert(!strcmp(g.list.d->name, "owner id"));
    file("Game.txt", "[beside]\n08000000 00000001");
    start();
    assert(!strcmp(g.list.d->name, "beside"));
    // the first choice makes the folder
    assert(cheats_set(s, 0, true) && !access(path("player/cheats/3ds/0004000000030700.on"), F_OK));
    file("player/cheats/3ds/Game.txt", "[rom]\n08000000 00000001");
    start();
    assert(!strcmp(g.list.d->name, "rom") && state(0) == 0);
    file("player/cheats/3ds/0004000000030700.txt",
         "[Coins]\n08000000 00000063\n[Broken]\nF0000000 00000000\n[Patch]\nDD000000 00000001\n00100000 E1A00000\n"
         "00104000 00000001\n00108000 00000001\nD0000000 00000000\n[Other]\n00100000 E3A00001");
#define ON "player/cheats/3ds/0004000000030700.on"
#define MARK "player/cheats/3ds/0004000000030700.trying"
    start();
    assert(cheats_count() == 4 && cheats_group_count() == 1 && state(1) == -1 && !cheats_set(s, 1, true));
    const char *name, *about;
    int group, exclusive = 1, on;
    assert(cheats_group(0, &name, &exclusive) && !strcmp(name, "Your codes") && !exclusive &&
           !cheats_group(1, &name, &on));
    assert(cheats_entry(1, &name, &about, &group, &on) && !strcmp(about, "This code can't be used here.") && !group);

    // nothing on: a frame touches nothing. The choice is written at once, a line of another list is kept
    cheats_frame(s);
    assert(!at(HEAP));
    assert(strstr(contents(ON), "\tbeside\n"));
    file(ON, "nonsense\n12345678\tGone\n");
    start();
    assert(cheats_set(s, 0, true) && state(0) == 1);
    char want[200];
    snprintf(want, sizeof want, "%08x\tCoins\nnonsense\n12345678\tGone\n", g.list.d[0].hash);
    assert(!strcmp(contents(ON), want));

    // the mark is there from the first change on, and goes after 60 s
    assert(access(MARK, F_OK) && !contents(MARK));
    cheats_frame(s);
    assert(at(HEAP) == 0x63 && contents(MARK));
    for (int i = 0; i < TRY_FRAMES - 2; i++) {
        cheats_frame(s);
    }
    assert(contents(MARK));
    cheats_frame(s);
    assert(!contents(MARK));
    // a cheat that begins to act later is tried anew; a normal end takes the mark away
    pad.pad.btns = 0;
    assert(cheats_set(s, 2, true));
    cheats_frame(s);
    assert(!contents(MARK) && at(TEXT) != 0xe1a00000 && !dropped.calls);
    pad.pad.btns = 1;
    cheats_frame(s);
    assert(contents(MARK) && at(TEXT) == 0xe1a00000 && at(RODATA) == 1 && at(DATA) == 1);
    assert(dropped.calls == 1 && dropped.start == TEXT && dropped.len == 4096);
    cheats_frame(s);
    assert(dropped.calls == 1);
    cheats_close();
    assert(!contents(MARK));

    // the next start has both on. The run stops in its first minute: they come back off, the choice stays
    start();
    assert(state(0) == 1 && state(2) == 1 && !cheats_held());
    fresh();
    cheats_frame(s);
    assert(contents(MARK));
    char before[400];
    snprintf(before, sizeof before, "%s", contents(ON));
    start();
    assert(cheats_held() && state(0) == 0 && state(2) == 0 && !g.on);
    put(HEAP, 0);
    cheats_frame(s);
    assert(!at(HEAP) && !strcmp(contents(ON), before) && contents(MARK));
    start();
    // still, however well a run without them ends: the third start does not try them again by itself
    assert(cheats_held() && !g.on);
    cheats_close();
    assert(contents(MARK));
    start();
    assert(cheats_held() && !g.on);
    assert(cheats_set(s, 0, true) && !cheats_held() && state(0) == 1);
    assert(!strcmp(contents(ON), want) && !contents(MARK));
    cheats_close();

    // one more, and the run stops: only that one is off at the next start, and stays so. The others are not forgotten
    fresh();
    start();
    cheats_frame(s);
    for (int i = 0; i < TRY_FRAMES; i++) {
        cheats_frame(s);
    }
    assert(!contents(MARK) && cheats_set(s, 2, true));
    cheats_frame(s);
    for (int run = 0; run < 3; run++) {
        start();
        assert(cheats_held() && state(0) == 1 && state(2) == 0 && g.on == 1);
        fresh();
        cheats_frame(s);
        if (run) {
            cheats_close();
        } else { // stops too, with the other one just begun
            char tried[200];
            snprintf(tried, sizeof tried, "%08x\tCoins\n%08x\tPatch\n", g.list.d[0].hash, g.list.d[2].hash);
            assert(!strcmp(contents(MARK), tried));
            snprintf(tried, sizeof tried, "%08x\tPatch\n", g.list.d[2].hash);
            file(MARK, tried);
        }
    }
    start();
    assert(cheats_set(s, 0, false) && cheats_set(s, 0, true) && !strcmp(contents(ON), want) && !contents(MARK));
    program_frees = 0;

    // off puts code and constants back, never the game's own data
    assert(cheats_set(s, 2, true));
    cheats_frame(s);
    dropped.calls = 0;
    pad.pad.btns = 0; // a condition does not matter any more
    assert(at(TEXT) == 0xe1a00000 && cheats_set(s, 2, false));
    assert(!memcmp(s->virtmem + TEXT, code, DATA - TEXT) && at(DATA) == 1 && dropped.calls == 1);
    assert(code_reads && program_frees == 1); // once for the whole patch
    // the same after a state that holds the patch, and in the state at start; what is on stays
    put(TEXT, 0xe1a00000);
    cheats_state_loaded(s);
    assert(!memcmp(s->virtmem + TEXT, code, DATA - TEXT) && program_frees == 2);
    put(TEXT, 0xe1a00000);
    put(RODATA, 1);
    s->sched.now = 1;
    start();
    assert(!memcmp(s->virtmem + TEXT, code, DATA - TEXT));
    s->sched.now = 0;
    // one of two patches of the same place goes off
    assert(cheats_set(s, 3, true) && cheats_set(s, 2, true));
    pad.pad.btns = 1;
    cheats_frame(s);
    assert(cheats_set(s, 2, false));
    cheats_frame(s);
    assert(at(TEXT) == 0xe3a00001);
    cheats_close();

    // not in a session, not with RGDS_CHEATS=0, and then no file is touched either
    file(MARK, "");
    session = true;
    start();
    assert(!cheats_count() && !cheats_held());
    session = false;
    setenv("RGDS_CHEATS", "0", 1);
    start();
    cheats_frame(s);
    cheats_close();
    assert(!cheats_count() && !cheats_group_count() && state(0) == 9 && !cheats_set(s, 0, true) && contents(MARK));
    // but a patch from a run with cheats does not come along in a state, at the start or later
    put(TEXT, 0xe1a00000);
    s->sched.now = 1;
    start();
    assert(!memcmp(s->virtmem + TEXT, code, DATA - TEXT) && dropped.calls == 1);
    put(RODATA, 1);
    cheats_state_loaded(s);
    assert(!memcmp(s->virtmem + TEXT, code, DATA - TEXT));
    s->sched.now = 0;
    unsetenv("RGDS_CHEATS");
    unlink(path(MARK));

    // limits: 2,000 codes, 1 MiB
    FILE* f = fopen(path("player/cheats/3ds/0004000000030700.txt"), "wb");
    for (int i = 0; i < 2001; i++) {
        fprintf(f, "[%d]\n08000000 00000001\n", i);
    }
    fclose(f);
    start();
    assert(cheats_count() == 2000);
    assert(!truncate(path("player/cheats/3ds/0004000000030700.txt"), TEXT_MAX + 1));
    start();
    assert(!cheats_count());
    // without a title only the names count, and nothing can be remembered
    title = 0;
    start();
    assert(cheats_count() == 1 && !strcmp(g.list.d->name, "rom") && cheats_set(s, 0, true) && !g.chosen[0]);
    title = 0x0004000000030700;
}

static void database(const char* db) {
    FILE* f = fopen(db, "rb");
    u32 head[2];
    assert(f && fread(head, 8, 1, f) == 1);
    int titles = head[1], cheats = 0, unusable = 0, most = 0, lines = 0;
    u8* index = malloc(titles * 20);
    assert(fread(index, 20, titles, f) == titles);
    fclose(f);
    fresh();
    CheatMachine m = {s, page_mapped, peek, poke, 0xfff, {100, 100}, 0, false};
    u64 last = 0;
    for (int i = 0; i < titles; i++) {
        u64 id;
        memcpy(&id, index + i * 20, 8);
        assert(id > last);
        last = id;
        memset(&g, 0, sizeof g);
        read_built_in(db, id);
        assert(g.list.n);
        if (g.list.n > most) {
            most = g.list.n;
        }
        for (int j = 0; j < g.list.n; j++) {
            Cheat* c = &g.list.d[j];
            assert(*c->name && !c->own);
            cheats++;
            lines += c->lines;
            unusable += !c->usable;
            m.steps = STEPS_FRAME;
            if (c->usable) {
                cheat_run(c, &m);
            }
        }
        g.dirty = g.dirty_end = 0;
    }
    memset(&g, 0, sizeof g);
    read_built_in(db, 1);
    read_built_in(db, ~0ull);
    assert(!g.list.n);
    printf("%d titles, %d cheats of %d lines, %d unusable, at most %d in one game\n", titles, cheats, lines, unusable,
           most);
    // damaged: cut short, and a bit changed anywhere
    f = fopen(db, "rb");
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    rewind(f);
    u8* all = malloc(size);
    assert(fread(all, 1, size, f) == size);
    fclose(f);
    char copy[700];
    snprintf(copy, sizeof copy, "%s/damaged.db", dir);
    for (int i = 0; i < 300; i++) {
        long cut = i < 100 ? rand() % size : size, where = i & 1 ? rand() % (8 + titles * 20) : rand() % size;
        all[where] ^= 1 << (i & 7);
        f = fopen(copy, "wb");
        fwrite(all, 1, cut, f);
        fclose(f);
        all[where] ^= 1 << (i & 7);
        for (int j = 0; j < 5; j++) {
            u64 id;
            memcpy(&id, index + rand() % titles * 20, 8);
            memset(&g, 0, sizeof g);
            read_built_in(copy, id);
        }
    }
}

int main(int argc, char** argv) {
    snprintf(dir, sizeof dir, "%s", argv[1]);
    u8* ram = mmap(nullptr, 0x20000000, PROT_NONE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    assert(ram != MAP_FAILED);
    s->virtmem = ram;
    map(TEXT, RODATA, PERM_R | PERM_X, true);
    map(RODATA, DATA, PERM_R, true);
    map(DATA, DATA_END, PERM_R | PERM_W, true);
    map(HEAP, HEAP_END, PERM_R | PERM_W, true);
    map(0x1ff7c000, 0x1ff80000, PERM_R | PERM_W, true);
    map(0x1ff80000, 0x1ff82000, PERM_R | PERM_W, false);
    machine();
    hostile();
    reader();
    files();
    if (argc > 2) {
        database(argv[2]);
    }
    puts("cheat codes passed");
}
