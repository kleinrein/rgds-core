// test_content.sh: the engine's update, extra content and mod files, on small games made here.
#include <dirent.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "3ds.h"
#include "emulator.h"
#include "services/am.h"

#ifndef BEFORE
#include "kernel/content.h"
#include "kernel/romfs.h"
#include "rgds_ext.h"
#endif

// ---- the machine around the tested files

bool g_infologs;
EmulatorState ctremu = {.romfilenoext = "rom", .region = 2};
static E3DS sys;
static KSession session;

static struct {
    u32 addr, size, perm;
} allocated[16];

static int allocations;

void gpu_invalidate_range(int* gpu, u32 paddr, u32 size) {}

void savestate_put(void* ss, const void* p, size_t n) {}

bool savestate_get(void* ss, void* p, size_t n) {
    return false;
}

void kobject_destroy(E3DS* s, KObject* o) {}

u32 handle_new(E3DS* s) {
    return HANDLE_BASE + 5;
}

KSession* session_create_arg(PortRequestHandlerArg f, u64 arg) {
    session = (KSession){.handler = f, .arg = arg};
    return &session;
}

u32 memory_virtalloc(E3DS* s, u32 addr, u32 size, u32 perm, u32 state) {
    allocated[allocations].addr = addr;
    allocated[allocations].size = size;
    allocated[allocations++].perm = perm;
    return addr;
}

#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        checks++;                                                                                                      \
        if (!(x)) {                                                                                                    \
            printf("test_content.c:%d: %s\n", __LINE__, #x);                                                           \
            exit(1);                                                                                                   \
        }                                                                                                              \
    } while (0)
static int checks;

#define CMD 0x0800'0000 // the test's own command buffer and data in the guest's memory
#define DATA 0x0810'0000
#define PATHS 0x0820'0000

static void machine_reset() {
    if (sys.romimage.fp) {
        fclose(sys.romimage.fp);
    }
    if (sys.virtmem) {
        munmap(sys.virtmem, BITL(32));
    }
    memset(&sys, 0, sizeof sys);
    sys.virtmem = mmap(nullptr, BITL(32), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    CHECK(sys.virtmem != MAP_FAILED);
    allocations = 0;
}

static u32* command(PortRequestHandler f, u32 number, u32 count, const u32* words) {
    u32* cmd = (u32*)&sys.virtmem[CMD];
    memset(cmd, 0xee, 256);
    IPCHeader h = {.command = number};
    cmd[0] = h.w;
    memcpy(&cmd[1], words, count * 4);
    u64 delay = 0;
    f(&sys, h, CMD, &delay);
    return cmd;
}

// ---- making files

typedef struct {
    u8* p;
    size_t n;
} Buf;

static void put(Buf* b, size_t at, const void* p, size_t n) {
    if (at + n > b->n) {
        b->p = realloc(b->p, at + n);
        memset(b->p + b->n, 0, at + n - b->n);
        b->n = at + n;
    }
    if (n) {
        memcpy(b->p + at, p, n);
    }
}

static void put32(Buf* b, size_t at, u32 v) {
    put(b, at, &v, 4);
}

static void put64(Buf* b, size_t at, u64 v) {
    put(b, at, &v, 8);
}

static void put_big(Buf* b, size_t at, u64 v, int bytes) {
    while (bytes--) {
        u8 x = v >> bytes * 8;
        put(b, at++, &x, 1);
    }
}

static size_t up(size_t v, size_t to) {
    return (v + to - 1) / to * to;
}

static void write_file(const char* path, const void* p, size_t n) {
    char dir[1024];
    snprintf(dir, sizeof dir, "%s", path);
    for (char* c = dir + 1; *c; c++) {
        if (*c == '/') {
            *c = 0;
            mkdir(dir, 0777);
            *c = '/';
        }
    }
    FILE* f = fopen(path, "wb");
    if (!f || (n && fwrite(p, n, 1, f) != 1) || fclose(f)) {
        perror(path);
        exit(1);
    }
}

static void write_text(const char* path, const char* text) {
    write_file(path, text, strlen(text));
}

static Buf read_file(const char* path) {
    Buf b = {};
    FILE* f = fopen(path, "rb");
    if (!f) {
        return b;
    }
    fseek(f, 0, SEEK_END);
    b.n = ftell(f);
    b.p = malloc(b.n + 1);
    rewind(f);
    if (b.n && fread(b.p, b.n, 1, f) != 1) {
        exit(1);
    }
    fclose(f);
    return b;
}

// A RomFS the way the usual tools make one: directories and files sorted, tables, then the data.
typedef struct {
    const char* path; // "a/b.bin"; one that ends with / is an empty directory
    const char* text;
} Entry;

typedef struct {
    Buf dirs, files, data;
    u32 dirhash[3], filehash[7];
} Making;

static u32 name_hash(u32 parent, const char* name, size_t n) {
    u32 h = parent ^ 123456789;
    for (size_t i = 0; i < n; i++) {
        h = (h >> 5 | h << 27) ^ (u8)name[i];
    }
    return h;
}

static void put_name(Buf* b, size_t at, const char* name, size_t n) {
    for (size_t i = 0; i < n; i++) {
        put(b, at + i * 2, (u16[]){(u8)name[i]}, 2);
    }
    put(b, at + up(n * 2, 4), "", 0);
}

static u32 make_dir(Making* m, const Entry* e, int count, const char* path, u32 parent) {
    size_t skip = strlen(path);
    const char* name = path;
    for (size_t i = 0; i + 1 < skip; i++) {
        if (path[i] == '/') {
            name = path + i + 1;
        }
    }
    size_t len = skip ? strlen(name) - 1 : 0;
    u32 at = m->dirs.n;
    if (!at) {
        parent = 0;
    }
    put32(&m->dirs, at, parent);
    put32(&m->dirs, at + 4, -1);
    put32(&m->dirs, at + 8, -1);
    put32(&m->dirs, at + 12, -1);
    u32* bucket = &m->dirhash[name_hash(parent, name, len) % 3];
    put32(&m->dirs, at + 16, *bucket);
    *bucket = at;
    put32(&m->dirs, at + 20, len * 2);
    put_name(&m->dirs, at + 24, name, len);

    size_t link = at + 12;
    Buf* linked = &m->dirs;
    for (int i = 0; i < count; i++) {
        const char* own = e[i].path + skip;
        if (strncmp(e[i].path, path, skip) || !*own || strchr(own, '/')) {
            continue;
        }
        u32 f = m->files.n;
        size_t n = strlen(own);
        put32(linked, link, f);
        put32(&m->files, f, at);
        put32(&m->files, f + 4, -1);
        put(&m->data, up(m->data.n, 16), "", 0);
        put64(&m->files, f + 8, m->data.n);
        put64(&m->files, f + 16, strlen(e[i].text));
        put(&m->data, m->data.n, e[i].text, strlen(e[i].text));
        bucket = &m->filehash[name_hash(at, own, n) % 7];
        put32(&m->files, f + 24, *bucket);
        *bucket = f;
        put32(&m->files, f + 28, n * 2);
        put_name(&m->files, f + 32, own, n);
        linked = &m->files;
        link = f + 4;
    }
    link = at + 8;
    char last[256] = "";
    for (int i = 0; i < count; i++) {
        const char* own = e[i].path + skip;
        const char* slash = strncmp(e[i].path, path, skip) ? nullptr : strchr(own, '/');
        if (!slash) {
            continue;
        }
        char sub[256];
        snprintf(sub, sizeof sub, "%.*s", (int)(slash + 1 - e[i].path), e[i].path);
        if (!strcmp(sub, last)) {
            continue;
        }
        strcpy(last, sub);
        put32(&m->dirs, link, m->dirs.n);
        u32 child = make_dir(m, e, count, sub, at);
        link = child + 4;
    }
    return at;
}

static Buf make_romfs(const Entry* e, int count) {
    Making m = {};
    memset(m.dirhash, 0xff, sizeof m.dirhash);
    memset(m.filehash, 0xff, sizeof m.filehash);
    make_dir(&m, e, count, "", 0);
    Buf b = {};
    put(&b, 0, "IVFC", 4);
    size_t at = 0x1000, pos = 0x28;
    put32(&b, at, 0x28);
    const void* parts[] = {m.dirhash, m.dirs.p, m.filehash, m.files.p};
    size_t sizes[] = {sizeof m.dirhash, m.dirs.n, sizeof m.filehash, m.files.n};
    for (int i = 0; i < 4; i++) {
        put32(&b, at + 4 + i * 8, pos);
        put32(&b, at + 8 + i * 8, sizes[i]);
        put(&b, at + pos, parts[i], sizes[i]);
        pos += sizes[i];
    }
    pos = up(pos, 16);
    put32(&b, at + 36, pos);
    put(&b, at + pos, m.data.p, m.data.n);
    put(&b, up(b.n, 0x200), "", 0);
    free(m.dirs.p);
    free(m.files.p);
    free(m.data.p);
    return b;
}

// Backwards LZ as the console's tools pack code: the first bytes stay, the rest repeats itself.
static Buf pack_code(Buf code, size_t keep) {
    Buf out = {}; // in the order it is read: from the end
    size_t at = code.n;
    while (at > keep) {
        size_t flag_at = out.n;
        u8 flag = 0;
        put(&out, flag_at, &flag, 1);
        for (int bit = 0; bit < 8 && at > keep; bit++) {
            size_t best = 0, where = 0;
            for (size_t d = 3; d < 0x1002 && at + d <= code.n; d++) {
                size_t n = 0;
                while (n < 18 && at - n > keep && code.p[at - 1 - n] == code.p[at - 1 - n + d]) {
                    n++;
                }
                if (n > best) {
                    best = n, where = d;
                }
            }
            if (best >= 3) {
                u16 token = (best - 3) << 12 | (where - 3);
                put(&out, out.n, (u8[]){token >> 8, token & 0xff}, 2);
                flag |= 0x80 >> bit;
                at -= best;
            } else {
                put(&out, out.n, &code.p[--at], 1);
            }
        }
        out.p[flag_at] = flag;
    }
    Buf b = {};
    put(&b, 0, code.p, keep);
    for (size_t i = 0; i < out.n; i++) {
        put(&b, keep + i, &out.p[out.n - 1 - i], 1);
    }
    while (b.n % 4) {
        put(&b, b.n, "\xff", 1);
    }
    size_t footer = b.n + 8 - (keep + out.n);
    put32(&b, b.n, (out.n + footer) | footer << 24);
    CHECK(code.n > b.n + 4);
    put32(&b, b.n, code.n - b.n - 4);
    free(out.p);
    return b;
}

#define TEXT_PAGES 2
#define RO_PAGES 1
#define DATA_SIZE 0x1234
#define CODE_SIZE ((TEXT_PAGES + RO_PAGES) * PAGE_SIZE + DATA_SIZE)

static Buf make_code(u8 seed) {
    Buf b = {};
    put(&b, CODE_SIZE - 1, "", 1);
    // the ends of the text and constant pages stay empty
    for (size_t i = 0; i < CODE_SIZE; i++) {
        bool used = i < 0x1f00 || (i >= 0x2000 && i < 0x2e00) || i >= 0x3000;
        b.p[i] = used ? (i < 0x400 ? i * 7 + (i >> 5) + seed : i % 61 + seed) : 0;
    }
    return b;
}

typedef struct {
    u64 title;
    const char* name; // null: no icon
    const char* banner;
    Buf code; // none: extra content, no program at all
    bool packed;
    bool crypto; // marked as encrypted
    u64 jump;    // 0: the title
    Buf romfs;
} Game;

static Buf make_ncch(Game g) {
    Buf b = {};
    put(&b, 0x100, "NCCH", 4);
    put64(&b, 0x108, g.title);
    put64(&b, 0x118, g.title);
    put(&b, 0x1ff, "", 1);
    if (!g.crypto) {
        b.p[0x18f] = 4;
    }
    if (g.code.n) {
        put32(&b, 0x180, 0x400);
        size_t x = 0x200;
        put(&b, x + 0x7ff, "", 1);
        b.p[x + 0xd] = g.packed;
        put32(&b, x + 0x10, 0x100000);
        put32(&b, x + 0x14, TEXT_PAGES);
        put32(&b, x + 0x18, 0x1f00);
        put32(&b, x + 0x1c, 0x4000);
        put32(&b, x + 0x20, 0x102000);
        put32(&b, x + 0x24, RO_PAGES);
        put32(&b, x + 0x28, 0xe00);
        put32(&b, x + 0x30, 0x103000);
        put32(&b, x + 0x34, 2);
        put32(&b, x + 0x38, DATA_SIZE);
        put32(&b, x + 0x3c, 0x5000);
        put64(&b, x + 0x1c8, g.jump ? g.jump : g.title);
        put64(&b, x + 0x200, g.title);
        size_t exefs = 0xa00, at = 0x200;
        put32(&b, 0x1a0, exefs / 0x200);
        Buf code = g.packed ? pack_code(g.code, 0x500) : g.code;
        Buf icon = {};
        if (g.name) {
            put(&icon, 0, "SMDH", 4);
            for (size_t i = 0; g.name[i]; i++) {
                put(&icon, 8 + 0x200 + 0x80 + i * 2, (u16[]){g.name[i]}, 2);
            }
            put(&icon, 0x36bf, "", 1);
            put32(&icon, 8 + 16 * 0x200 + 0x10, 0x7fffffff);
        }

        struct {
            const char* name;
            const void* p;
            size_t n;
        } files[] = {
            {".code", code.p, code.n}, {"banner", g.banner, g.banner ? strlen(g.banner) : 0}, {"icon", icon.p, icon.n}};

        put(&b, exefs + 0x1ff, "", 1);
        for (int i = 0; i < 3; i++) {
            if (!files[i].n) {
                continue;
            }
            put(&b, exefs + i * 16, files[i].name, strlen(files[i].name));
            put32(&b, exefs + i * 16 + 8, at - 0x200);
            put32(&b, exefs + i * 16 + 12, files[i].n);
            put(&b, exefs + at, files[i].p, files[i].n);
            at = up(at + files[i].n, 0x200);
        }
        put(&b, exefs + at, "", 0);
        put32(&b, 0x1a4, at / 0x200);
        if (g.packed) {
            free(code.p);
        }
        free(icon.p);
    }
    if (g.romfs.n) {
        size_t at = up(b.n, 0x1000);
        put32(&b, 0x1b0, at / 0x200);
        put32(&b, 0x1b4, g.romfs.n / 0x200);
        put(&b, at, g.romfs.p, g.romfs.n);
    }
    put32(&b, 0x104, b.n / 0x200);
    return b;
}

static Buf make_ncsd(Buf ncch) {
    Buf b = {};
    put(&b, 0x100, "NCSD", 4);
    put32(&b, 0x120, 0x4000 / 0x200);
    put32(&b, 0x124, ncch.n / 0x200);
    put(&b, 0x4000, ncch.p, ncch.n);
    // a card's other parts follow the game
    for (int i = 0; i < 0x400; i++) {
        put(&b, b.n, "\x5a", 1);
    }
    return b;
}

typedef struct {
    u16 index;
    bool absent;
    Buf body;
} Part;

#define TMD_AT 0x2100 // what the hostile cases aim at: header, 0x40 of certificates and a ticket

static Buf make_cia(u64 title, u16 version, const Part* parts, int count) {
    Buf b = {};
    put32(&b, 0, 0x2020);
    put32(&b, 8, 0x30);
    size_t ticket = 0x2040 + 0x40;
    put32(&b, 12, 0x350);
    put_big(&b, ticket, 0x10004, 4);
    put_big(&b, ticket + 0x140 + 0x90, 0x1122334455667788 + count, 8);
    put_big(&b, ticket + 0x140 + 0x9c, title, 8);
    put_big(&b, ticket + 0x140 + 0xa6, version, 2);
    put(&b, ticket + 0x34f, "", 1);
    size_t tmd = up(ticket + 0x350, 64), t = tmd + 0x140;
    put32(&b, 16, 0x140 + 0x9c4 + count * 0x30);
    put_big(&b, tmd, 0x10004, 4);
    put_big(&b, t + 0x4c, title, 8);
    put_big(&b, t + 0x54, 0x40, 4);
    put_big(&b, t + 0x9c, version, 2);
    put_big(&b, t + 0x9e, count, 2);
    size_t at = up(t + 0x9c4 + count * 0x30, 64);
    for (int i = 0; i < count; i++) {
        size_t r = t + 0x9c4 + i * 0x30;
        put_big(&b, r, 0x100 + i, 4);
        put_big(&b, r + 4, parts[i].index, 2);
        put_big(&b, r + 6, 0x4000, 2);
        put_big(&b, r + 8, parts[i].body.n, 8);
        put_big(&b, r + 0x2f, 0, 1);
        if (parts[i].absent) {
            continue;
        }
        b.p[0x20 + parts[i].index / 8] |= 0x80 >> parts[i].index % 8;
        put(&b, at, parts[i].body.p, parts[i].body.n);
        at += parts[i].body.n;
    }
    put64(&b, 24, at - up(t + 0x9c4 + count * 0x30, 64));
    return b;
}

#define GAME 0x0004'0000'0003'0700
#define UPDATE 0x0004'000e'0003'0700
#define EXTRA 0x0004'008c'0003'0701

static const Entry base_files[] = {
    {"data/a.bin", "the first file"},    {"data/b.bin", "the second"},
    {"data/deep/c.bin", "far down"},     {"empty/", ""},
    {"sound/Song.bcstm", "la la la la"}, {"zero", ""},
};
static const Entry update_files[] = {{"data/b.bin", "the second, mended"}, {"new.txt", "only in the update"}};
static const Entry extra_files[] = {{"level.bin", "one more level"}};

static void make_games(Buf code, Buf code2) {
    Buf romfs = make_romfs(base_files, countof(base_files));
    Buf ncch = make_ncch((Game){GAME, "Base: Game", "old banner", code, .romfs = romfs});
    Buf card = make_ncsd(ncch);
    write_file("plain.3ds", card.p, card.n);
    write_file("bare.cxi", ncch.p, ncch.n);
    Buf manual = make_ncch((Game){GAME, .romfs = romfs});
    Buf cia = make_cia(GAME, 0, (Part[]){{0, false, ncch}, {1, false, manual}}, 2);
    write_file("game.cia", cia.p, cia.n);
    Buf packed = make_ncch((Game){GAME, "Base: Game", "old banner", code, .packed = true, .romfs = romfs});
    Buf packed_card = make_ncsd(packed);
    write_file("packed.3ds", packed_card.p, packed_card.n);

    Buf newer = make_romfs(update_files, countof(update_files));
    Buf update =
        make_ncch((Game){UPDATE, "Another name", "new banner", code2, .packed = true, .crypto = true, .romfs = newer});
    cia = make_cia(UPDATE, 1040, (Part[]){{0, false, update}}, 1);
    write_file("update.cia", cia.p, cia.n);
    update = make_ncch((Game){UPDATE, "Another name", "new banner", code2});
    cia = make_cia(UPDATE, 1056, (Part[]){{0, false, update}}, 1);
    write_file("update-code.cia", cia.p, cia.n);
    update = make_ncch((Game){UPDATE, "x", "x", code2, .crypto = true, .jump = 5, .romfs = newer});
    cia = make_cia(UPDATE, 1040, (Part[]){{0, false, update}}, 1);
    write_file("locked.cia", cia.p, cia.n);

    Buf more = make_romfs(extra_files, 1);
    Buf part = make_ncch((Game){EXTRA, .romfs = more});
    // number 9 is far enough to need the second byte of the bits
    cia = make_cia(EXTRA, 16, (Part[]){{0, false, part}, {1, true, part}, {9, false, part}}, 3);
    write_file("extra.cia", cia.p, cia.n);
    Buf closed = make_ncch((Game){EXTRA, .crypto = true, .romfs = more});
    cia = make_cia(EXTRA, 16, (Part[]){{0, false, part}, {1, false, closed}}, 2);
    write_file("extra-locked.cia", cia.p, cia.n);
}

// ---- what a game asks and gets

static u32 load(const char* path) {
    const char* ext = strrchr(path, '.');
    if (!strcmp(ext, ".cxi")) {
        return load_ncch(&sys, (char*)path, 0);
    }
#ifndef BEFORE
    if (!strcmp(ext, ".cia")) {
        return load_cia(&sys, (char*)path);
    }
#endif
    return load_ncsd(&sys, (char*)path);
}

static KSession* open_self(u32 type, const char* name) {
    u32* path = (u32*)&sys.virtmem[PATHS];
    memset(path, 0, 32);
    path[0] = type;
    strcpy((char*)&path[1], name);
    return fs_open_file(&sys, fs_open_archive(&sys, ARCHIVE_SELFNCCH, FSPATH_EMPTY, nullptr), FSPATH_BINARY, path, 20,
                        1);
}

static u32 read_open(u64 arg, u64 offset, u32 size) {
    memset(&sys.virtmem[DATA], 0xcc, size);
    u32* cmd = (u32*)&sys.virtmem[CMD];
    IPCHeader h = {.command = 0x0802};
    cmd[1] = offset;
    cmd[2] = offset >> 32;
    cmd[3] = size;
    cmd[5] = DATA;
    u64 delay = 0;
    port_handle_fs_selfncch(&sys, h, CMD, &delay, arg);
    CHECK(cmd[0] == IPCHDR(2, 0) && !cmd[1]);
    return cmd[2];
}

static void am_questions(void (*answer)(const u32*)) {
    u32* title = (u32*)&sys.virtmem[PATHS];
    title[0] = (u32)EXTRA;
    title[1] = EXTRA >> 32;
    const u32 lo = (u32)EXTRA, hi = EXTRA >> 32;
    answer(command(port_handle_am, 0x1001, 3, (u32[]){1, lo, hi}));
    answer(command(port_handle_am, 0x1002, 8, (u32[]){1, lo, hi, 0, 0, PATHS, 0, DATA}));
    answer(command(port_handle_am, 0x1003, 7, (u32[]){4, 1, lo, hi, 0, 0, DATA}));
    answer(command(port_handle_am, 0x1005, 6, (u32[]){1, 1, 0, PATHS, 0, DATA}));
    answer(command(port_handle_am, 0x1007, 6, (u32[]){4, lo, hi, 0, 0, DATA}));
    answer(command(port_handle_am, 0x100d, 6, (u32[]){1, 1, 0, PATHS, 0, DATA}));
}

static void show_answer(const u32* cmd) {
    for (int i = 0; i < 16; i++) {
        printf("%08x ", cmd[i]);
    }
    for (int i = 0; i < 128; i++) {
        printf("%02x", sys.virtmem[DATA + i]);
    }
    printf("\n");
}

// everything a plain start does, for the engine from before to compare with
static void show_plain(const char* path) {
    machine_reset();
#ifndef BEFORE
    CHECK(content_open(&sys, path));
#endif
    printf("entry %x\n", load(path));
    for (int i = 0; i < allocations; i++) {
        printf("alloc %x %x %x\n", allocated[i].addr, allocated[i].size, allocated[i].perm);
    }
    u64 sum = 0xcbf29ce484222325;
    for (u32 at = 0x100000; at < 0x120000; at++) {
        sum = (sum ^ sys.virtmem[at]) * 0x100000001b3;
    }
    printf("memory %016lx\n", (unsigned long)sum);
    printf("offsets %x %x %x %x\n", sys.romimage.exheader_off, sys.romimage.exefs_off, sys.romimage.smdh_off,
           sys.romimage.romfs_off);
    printf("name %s region %d\n", sys.romimage.name, sys.romimage.region);
    static const char* const names[] = {"icon", "banner", "logo"};
    u32 opened[] = {0, 5};
    for (int i = 0; i < 5; i++) {
        KSession* ses = i < 2 ? open_self(opened[i], "") : open_self(2, names[i - 2]);
        printf("open %d: %lx\n", i, ses ? (unsigned long)ses->arg : 0);
        if (!ses) {
            continue;
        }
        for (u64 at = 0; at < 0x2000; at += 0x350) {
            printf("read %x: ", read_open(ses->arg, at, 0x40));
            show_answer((u32*)&sys.virtmem[CMD]);
        }
        show_answer(command((PortRequestHandler)port_handle_am, 0x9999, 0, nullptr));
        u32* cmd = (u32*)&sys.virtmem[CMD];
        u64 delay = 0;
        port_handle_fs_selfncch(&sys, (IPCHeader){.command = 0x0804}, CMD, &delay, ses->arg);
        show_answer(cmd);
    }
    u64 extra = EXTRA;
    printf("archive %lx\n", (unsigned long)fs_open_archive(&sys, 0x2345678a, FSPATH_BINARY, &extra));
    am_questions(show_answer);
}

#ifndef BEFORE

// ---- with content

static const char* said; // what the last refused start wrote

static bool open_quietly(const char* rom) {
    static Buf log;
    fflush(stderr);
    int keep = dup(2), to = open("said.txt", O_RDWR | O_CREAT | O_TRUNC, 0666);
    dup2(to, 2);
    close(to);
    bool ok = content_open(&sys, rom);
    fflush(stderr);
    dup2(keep, 2);
    close(keep);
    free(log.p);
    log = read_file("said.txt");
    if (log.p) {
        log.p[log.n] = 0;
    }
    said = (char*)log.p;
    return ok;
}

static bool start(const char* rom, const char* text) {
    machine_reset();
    unsetenv("RGDS_CTR_CONTENT");
    if (text) {
        write_text("content.tsv", text);
        setenv("RGDS_CTR_CONTENT", "content.tsv", 1);
    }
    return open_quietly(rom);
}

// a start that is refused says why, in one line
static bool refused(const char* text, const char* why) {
    if (start("plain.3ds", text)) {
        return false;
    }
    const char* end = strchr(said, '\n');
    bool ok = !strncmp(said, "rgds content: ", 14) && end && !end[1] && strstr(said, why);
    if (!ok) {
        printf("said: %s", said);
    }
    return ok;
}

static u64 size_of(const char* path) {
    struct stat st;
    return stat(path, &st) ? 0 : st.st_size;
}

static char* content(const char* lines) {
    static char text[4096];
    snprintf(text, sizeof text, "rgds-content\t1\ntitle\t0004000000030700\nid\t3f2a9c0011d4e7b8\n%s", lines);
    return text;
}

static char* line(const char* kind, u64 title, u32 version, const char* path) {
    static char lines[4][512];
    static int at;
    char* l = lines[at++ % 4];
    int n = snprintf(l, 512, "%s\t", kind);
    if (strcmp(kind, "update")) { // an update's title is the game's
        n += snprintf(l + n, 512 - n, "%016lX\t", (unsigned long)title);
    }
    snprintf(l + n, 512 - n, "%u\t%lu\t%s\n", version, (unsigned long)size_of(path), path);
    return l;
}

// a file as a game finds it: by the hash of its name, through what the session reads and nothing else
static Buf find_file(u64 arg, const char* path) {
    Buf none = {};
    u32 h[10];
    CHECK(read_open(arg, 0, sizeof h) == sizeof h);
    memcpy(h, &sys.virtmem[DATA], sizeof h);
    CHECK(h[0] == 0x28);
    u8* tables = malloc(h[9]);
    CHECK(read_open(arg, 0, h[9]) == h[9]);
    memcpy(tables, &sys.virtmem[DATA], h[9]);
    u32 dir = 0;
    while (true) {
        const char* slash = strchr(path, '/');
        size_t bytes = slash ? slash - path : strlen(path);
        char name[256];
        snprintf(name, sizeof name, "%.*s", (int)bytes, path);
        u16 wide[256];
        size_t n = 0;
        for (const u8* c = (u8*)name; *c; n++) { // up to three bytes a letter
            if (*c < 0x80) {
                wide[n] = *c++;
            } else if (*c < 0xe0) {
                wide[n] = (c[0] & 31) << 6 | (c[1] & 63), c += 2;
            } else {
                wide[n] = (c[0] & 15) << 12 | (c[1] & 63) << 6 | (c[2] & 63), c += 3;
            }
        }
        u32 hash = dir ^ 123456789;
        for (size_t i = 0; i < n; i++) {
            hash = (hash >> 5 | hash << 27) ^ wide[i];
        }
        int kind = slash ? 0 : 2, words = slash ? 6 : 8;
        u32* bucket = (u32*)(tables + h[1 + kind * 2]);
        u32 at = bucket[hash % (h[2 + kind * 2] / 4)];
        u32* e = nullptr;
        for (; at != 0xffffffff; at = e[words - 2]) {
            e = (u32*)(tables + h[3 + kind * 2] + at);
            if (e[0] == dir && e[words - 1] == n * 2 && !memcmp(e + words, wide, n * 2)) {
                break;
            }
        }
        if (at == 0xffffffff) {
            free(tables);
            return none;
        }
        if (!slash) {
            u64 where, size;
            memcpy(&where, &e[2], 8);
            memcpy(&size, &e[4], 8);
            Buf b = {malloc(size + 1), size};
            CHECK(read_open(arg, h[9] + where, size) == size);
            memcpy(b.p, &sys.virtmem[DATA], size);
            b.p[size] = 0;
            free(tables);
            return b;
        }
        dir = at;
        path = slash + 1;
    }
}

static bool holds(u64 arg, const char* path, const char* text) {
    Buf b = find_file(arg, path);
    bool same = text ? b.p && b.n == strlen(text) && !memcmp(b.p, text, b.n) : !b.p;
    if (!same) {
        printf("%s: %s, not %s\n", path, b.p ? (char*)b.p : "missing", text ? text : "missing");
    }
    free(b.p);
    return same;
}

// how many files and directories there are when a game lists them all
static void count_tree(const u8* tables, const u32* h, u32 dir, int* dirs, int* files) {
    const u32* d = (u32*)(tables + h[3] + dir);
    for (u32 f = d[3]; f != 0xffffffff; f = ((u32*)(tables + h[7] + f))[1]) {
        CHECK(((u32*)(tables + h[7] + f))[0] == dir);
        ++*files;
    }
    for (u32 c = d[2]; c != 0xffffffff; c = ((u32*)(tables + h[3] + c))[1]) {
        CHECK(((u32*)(tables + h[3] + c))[0] == dir);
        ++*dirs;
        count_tree(tables, h, c, dirs, files);
    }
}

static void listed(u64 arg, int* dirs, int* files) {
    *dirs = *files = 0;
    CHECK(read_open(arg, 0, 0x28) == 0x28);
    u32 size = ((u32*)&sys.virtmem[DATA])[9];
    CHECK(read_open(arg, 0, size) == size);
    count_tree(&sys.virtmem[DATA], (u32*)&sys.virtmem[DATA], 0, dirs, files);
}

static bool code_is(const Buf code, u32 at, u32 n) {
    return !memcmp(&sys.virtmem[0x100000 + at], code.p + at, n);
}

static u64 self(u32 type, const char* name) {
    KSession* ses = open_self(type, name);
    CHECK(ses);
    return ses->arg;
}

static u64 size_answer(u64 arg) {
    u32* cmd = (u32*)&sys.virtmem[CMD];
    u64 delay = 0;
    port_handle_fs_selfncch(&sys, (IPCHeader){.command = 0x0804}, CMD, &delay, arg);
    CHECK(cmd[0] == IPCHDR(3, 0) && !cmd[1]);
    return cmd[2] | (u64)cmd[3] << 32;
}

static void test_plain() {
    Buf code = make_code(1);
    static const char* const games[] = {"plain.3ds", "packed.3ds", "bare.cxi", "game.cia"};
    for (int i = 0; i < countof(games); i++) {
        CHECK(start(games[i], nullptr));
        CHECK(!*said && content_title() == GAME && !content_changes_game() && !content_text(nullptr));
        CHECK(load(games[i]) == 0x100000);
        CHECK(code_is(code, 0, CODE_SIZE));
        // the name of the save folder: the same whichever file the game came in
        CHECK(!strcmp(sys.romimage.name, "Base: Game") && sys.romimage.region == 2);
        CHECK(self(0, "") == sys.romimage.romfs_off && self(5, "") == sys.romimage.romfs_off);
        CHECK(holds(self(0, ""), "data/deep/c.bin", "far down"));
        CHECK(self(2, "banner") >> 56 == 0 && !open_self(2, "logo"));
        u8 part[0x2000];
        CHECK(content_code_read(0x100000 + 0x1e00, part, 0x2000) && !memcmp(part, code.p + 0x1e00, 0x2000));
        CHECK(!content_code_read(0x104ff0, part, 0x20) && !content_code_read(0xff000, part, 1));
    }
    free(code.p);
}

static void test_update() {
    Buf code = make_code(90), romfs = make_romfs(update_files, countof(update_files));
    CHECK(start("plain.3ds", content(line("update", UPDATE, 1040, "update.cia"))));
    CHECK(!*said && content_changes_game() && content_title() == GAME);
    u32 n;
    CHECK(!strcmp(content_text(&n), content(line("update", UPDATE, 1040, "update.cia"))) &&
          n == strlen(content_text(&n)));
    CHECK(load("plain.3ds") == 0x100000 && code_is(code, 0, CODE_SIZE));
    CHECK(!strcmp(sys.romimage.name, "Base: Game"));
    CHECK(self(0, "") == sys.romimage.romfs_off);
    CHECK(holds(self(0, ""), "data/b.bin", "the second"));
    u64 patch = self(5, "");
    CHECK(holds(patch, "data/b.bin", "the second, mended") && holds(patch, "new.txt", "only in the update"));
    // as it lies in the file, and no further
    CHECK(size_answer(patch) == romfs.n - 0x1000);
    CHECK(read_open(patch, 0, romfs.n) == romfs.n - 0x1000);
    CHECK(!memcmp(&sys.virtmem[DATA], romfs.p + 0x1000, romfs.n - 0x1000));
    CHECK(!read_open(patch, romfs.n, 16) && !read_open(patch, ~0ull, 16));
    CHECK(size_answer(self(2, "banner")) == 10 && read_open(self(2, "banner"), 0, 99) == 10);
    CHECK(!memcmp(&sys.virtmem[DATA], "new banner", 10));
    CHECK(self(2, "icon") >> 56 == 0);
    u8 part[16];
    CHECK(content_code_read(0x100000, part, 16) && !memcmp(part, code.p, 16));

    CHECK(start("game.cia", content(line("update", UPDATE, 1056, "update-code.cia"))));
    CHECK(load("game.cia") == 0x100000 && code_is(code, 0, CODE_SIZE));
    CHECK(self(5, "") == sys.romimage.romfs_off);
    free(code.p);
    free(romfs.p);
}

static u32 answers[6][16];
static u8 lists[6][128];
static int answered;

static void keep_answer(const u32* cmd) {
    memcpy(answers[answered], cmd, sizeof answers[0]);
    memcpy(lists[answered++], &sys.virtmem[DATA], sizeof lists[0]);
    memset(&sys.virtmem[DATA], 0, sizeof lists[0]);
}

static void test_extra() {
    CHECK(start("plain.3ds", content(line("extra", EXTRA, 16, "extra.cia"))));
    CHECK(!content_changes_game() && load("plain.3ds") == 0x100000);
    Buf code = make_code(1);
    CHECK(code_is(code, 0, CODE_SIZE));
    free(code.p);
    CHECK(self(0, "") == sys.romimage.romfs_off && self(5, "") == sys.romimage.romfs_off);
    u64 title = EXTRA, other = EXTRA + 1;
    u64 archive = fs_open_archive(&sys, 0x2345678a, FSPATH_BINARY, &title);
    CHECK(archive != -1ull && fs_open_archive(&sys, 0x2345678a, FSPATH_BINARY, &other) == -1ull);
    u32 path[5] = {0, 9, 0};
    KSession* ses = fs_open_file(&sys, archive, FSPATH_BINARY, path, 20, 1);
    CHECK(ses && holds(ses->arg, "level.bin", "one more level"));
    CHECK(read_open(ses->arg, 0, 0x100000) == size_answer(ses->arg));
    path[1] = 1; // paid for, but not in the file
    CHECK(!fs_open_file(&sys, archive, FSPATH_BINARY, path, 20, 1));
    path[1] = 0, path[2] = 1;
    CHECK(!fs_open_file(&sys, archive, FSPATH_BINARY, path, 20, 1));

    answered = 0;
    memset(&sys.virtmem[DATA], 0, sizeof lists[0]);
    am_questions(keep_answer);

    struct {
        u16 index, type;
        u32 id;
        u64 size;
        u8 rights, rest[7];
    } info[3];

    CHECK(!answers[0][1] && answers[0][2] == 3);
    CHECK(!answers[1][1]);
    CHECK(!answers[2][1] && answers[2][2] == 3);
    memcpy(info, lists[2], sizeof info);
    CHECK(info[2].index == 9 && info[2].id == 0x102 && info[2].type == 0x4000 && info[2].rights == 3);
    CHECK(info[2].size && info[1].index == 1 && !info[1].rights);
    u64 words[3];
    memcpy(words, lists[3], sizeof words);
    CHECK(!answers[3][1] && words[0] == EXTRA && words[1] == info[0].size * 2 && words[2] == (0x40ull << 32 | 16));
    memcpy(words, lists[4], sizeof words);
    CHECK(!answers[4][1] && answers[4][2] == 1);
    CHECK(words[0] == EXTRA && words[1] == 0x1122334455667788 + 3 && words[2] == (0x350ull << 32 | 16));
    // no update: as without any content
    CHECK(answers[5][0] == IPCHDR(1, 0) && !answers[5][1]);

    u16* wanted = (u16*)&sys.virtmem[PATHS];
    wanted[0] = 9;
    u32 ask[] = {1, (u32)EXTRA, EXTRA >> 32, 1, 0, PATHS, 0, DATA};
    CHECK(!command(port_handle_am, 0x1002, 8, ask)[1]);
    memcpy(info, &sys.virtmem[DATA], sizeof info[0]);
    CHECK(info[0].index == 9 && info[0].id == 0x102);
    wanted[0] = 4;
    CHECK(command(port_handle_am, 0x1002, 8, ask)[1]);

    char both[1024];
    snprintf(both, sizeof both, "%s%s", line("update", UPDATE, 1040, "update.cia"),
             line("extra", EXTRA, 16, "extra.cia"));
    CHECK(start("plain.3ds", content(both)));
    u64 asked = UPDATE;
    memcpy(&sys.virtmem[PATHS], &asked, 8);
    CHECK(!command(port_handle_am, 0x100d, 6, (u32[]){1, 1, 0, PATHS, 0, DATA})[1]);
    memcpy(words, &sys.virtmem[DATA], sizeof words);
    CHECK(words[0] == UPDATE && (u16)words[2] == 1040);
}

static u32 crc(const u8* p, size_t n) {
    u32 c = ~0u;
    for (size_t i = 0; i < n; i++) {
        for (int b = 0; b < 8; b++) {
            c = c >> 1 ^ (((c ^ p[i] >> b) & 1) ? 0xedb88320 : 0);
        }
    }
    return ~c;
}

static void put_number(Buf* b, u64 v) {
    while (true) {
        u8 x = v & 0x7f;
        v >>= 7;
        if (!v) {
            x |= 0x80;
        }
        put(b, b->n, &x, 1);
        if (!v) {
            return;
        }
        v--;
    }
}

// every kind of step: keep, new bytes, from the source, and a run out of its own output
static Buf make_bps(Buf from, Buf* to) {
    Buf b = {}, out = {};
    put(&b, 0, "BPS1", 4);
    size_t keep = 0x40, copy = 0x100, run = 0x50;
    size_t rest = from.n - keep - 4 - copy - run;
    put_number(&b, from.n);
    put_number(&b, from.n);
    put_number(&b, 3);
    put(&b, b.n, "hey", 3);
    put_number(&b, (keep - 1) << 2);
    put(&out, 0, from.p, keep);
    put_number(&b, 3 << 2 | 1);
    put(&b, b.n, "ABCD", 4);
    put(&out, out.n, "ABCD", 4);
    put_number(&b, (copy - 1) << 2 | 2);
    put_number(&b, 0x300 << 1);
    put(&out, out.n, from.p + 0x300, copy);
    put_number(&b, (run - 1) << 2 | 3);
    put_number(&b, (keep + 2) << 1);
    for (size_t i = 0; i < run; i++) {
        put(&out, out.n, (u8[]){out.p[keep + 2 + i]}, 1);
    }
    put_number(&b, 0 << 2 | 2); // one byte, from before where the last copy ended
    put_number(&b, 0x3f0 << 1 | 1);
    put(&out, out.n, from.p + 0x10, 1);
    put_number(&b, (rest - 2) << 2);
    put(&out, out.n, from.p + out.n, rest - 1);
    CHECK(out.n == from.n);
    put32(&b, b.n, crc(from.p, from.n));
    put32(&b, b.n, crc(out.p, out.n));
    put32(&b, b.n, crc(b.p, b.n));
    *to = out;
    return b;
}

static void test_code_mods() {
    Buf code = make_code(1);
    const char ips[] = "PATCH\x00\x00\x10\x00\x03xyz\x00\x00\x20\x00\x00\x00\x05q\x00\x1f\xf0\x00\x04tailEOF";
    write_file("mods/ips/code.ips", ips, sizeof ips - 1);
    CHECK(start("packed.3ds", content("mod\tips\tmods/ips\n")) && content_changes_game());
    CHECK(load("packed.3ds") == 0x100000);
    CHECK(!memcmp(&sys.virtmem[0x100010], "xyz", 3) && !memcmp(&sys.virtmem[0x100020], "qqqqq", 5));
    // past the end of the text, where patches put code of their own
    CHECK(!memcmp(&sys.virtmem[0x101ff0], "tail", 4) && code_is(code, 0x30, 0x1000));
    u8 part[4];
    CHECK(content_code_read(0x101ff0, part, 4) && !memcmp(part, "tail", 4));
    CHECK(self(0, "") == sys.romimage.romfs_off);

    Buf changed, bps = make_bps(code, &changed);
    write_file("mods/bps/exefs/code.bps", bps.p, bps.n);
    CHECK(start("plain.3ds", content("mod\tbps\tmods/bps\n")) && load("plain.3ds") == 0x100000);
    CHECK(code_is(changed, 0, CODE_SIZE));
    // made for the code as it was, so after another mod it no longer fits
    CHECK(refused(content("mod\tips\tmods/ips\nmod\tbps\tmods/bps\n"), "code.bps does not fit"));
    CHECK(start("plain.3ds", content("mod\tbps\tmods/bps\nmod\tips\tmods/ips\n")) && load("plain.3ds") == 0x100000);
    CHECK(!memcmp(&sys.virtmem[0x100010], "xyz", 3) && code_is(changed, 0x40, 0x100));

    Buf code2 = make_code(7);
    write_file("mods/bin/code.bin", code2.p, code2.n);
    Buf game = read_file("bare.cxi");
    game.p[0x200 + 0x1d] = 0x80; // a larger stack
    write_file("mods/bin/exheader.bin", game.p + 0x200, 0x800);
    CHECK(start("packed.3ds", content("mod\tbin\tmods/bin\n")) && load("packed.3ds") == 0x100000);
    CHECK(code_is(code2, 0, CODE_SIZE) && allocated[3].size == 0x8000);
    CHECK(!strcmp(sys.romimage.name, "Base: Game"));
    write_file("mods/short/code.bin", code2.p, 0x2100);
    CHECK(start("plain.3ds", content("mod\tshort\tmods/short\n")) && load("plain.3ds") == 0x100000);
    CHECK(code_is(code2, 0, 0x2100) && !sys.virtmem[0x102100]);

    // broken ones: nothing of a mod that does not fit is used
    for (size_t n = 0; n < sizeof ips - 1; n += 3) {
        write_file("mods/half/code.ips", ips, n);
        CHECK(refused(content("mod\thalf\tmods/half\n"), "code.ips does not fit"));
    }
    const char far[] = "PATCH\xff\xff\x10\x00\x03xyzEOF";
    write_file("mods/half/code.ips", far, sizeof far - 1);
    CHECK(refused(content("mod\thalf\tmods/half\n"), "does not fit"));
    for (size_t i = 0; i < bps.n; i++) {
        Buf bad = {};
        put(&bad, 0, bps.p, bps.n);
        bad.p[i] ^= 0x41;
        // the last sum made right again, so that what is behind it is reached
        if (i < bps.n - 4 && i % 2) {
            put32(&bad, bad.n - 4, crc(bad.p, bad.n - 4));
        }
        write_file("mods/half/code.bps", bad.p, bad.n);
        remove("mods/half/code.ips");
        bool same = i >= 4 && i < 16; // the note may say anything
        if (!same || !start("plain.3ds", content("mod\thalf\tmods/half\n"))) {
            CHECK(refused(content("mod\thalf\tmods/half\n"), "code.bps does not fit"));
        }
        free(bad.p);
    }
    Buf beyond = {}; // more of the program than there is
    put(&beyond, 0, "BPS1", 4);
    put_number(&beyond, code.n);
    put_number(&beyond, code.n * 2);
    put_number(&beyond, 0);
    put_number(&beyond, (code.n * 2 - 1) << 2);
    put32(&beyond, beyond.n, crc(code.p, code.n));
    put32(&beyond, beyond.n, 0);
    put32(&beyond, beyond.n, crc(beyond.p, beyond.n));
    write_file("mods/half/code.bps", beyond.p, beyond.n);
    CHECK(refused(content("mod\thalf\tmods/half\n"), "code.bps does not fit"));
    free(beyond.p);
    write_file("mods/header/exheader.bin", "short", 5);
    CHECK(refused(content("mod\theader\tmods/header\n"), "exheader.bin"));
    put32(&game, 0x200 + 0x14, 0x7fffffff); // pages without end
    write_file("mods/header/exheader.bin", game.p + 0x200, 0x800);
    CHECK(refused(content("mod\theader\tmods/header\n"), "does not fit in memory"));
    mkdir("mods/nothing", 0777);
    CHECK(refused(content("mod\tnothing\tmods/nothing\n"), "nothing to use"));
    CHECK(refused(content("mod\tgone\tmods/gone\n"), "nothing to use"));
    free(code.p), free(code2.p), free(bps.p), free(changed.p), free(game.p);
}

static void test_files() {
    // with nothing laid over it the new tables are the old ones, byte for byte
    Buf raw = make_romfs(base_files, countof(base_files));
    write_file("base.romfs", raw.p, raw.n);
    write_file("whole.romfs", raw.p, raw.n);
    mkdir("mods/void", 0777);
    RomFS r;
    int fd = open("base.romfs", O_RDONLY);
    CHECK(romfs_open(&r, fd, 0x1000, raw.n - 0x1000) && romfs_overlay(&r, "mods/void") && romfs_seal(&r) && r.tables);
    u8* all = malloc(raw.n);
    CHECK(r.size == raw.n - 0x1000 && romfs_read(&r, 0, all, raw.n) == raw.n - 0x1000);
    CHECK(!memcmp(all, raw.p + 0x1000, raw.n - 0x1000));
    romfs_close(&r);
    close(fd);
    free(all);
    free(raw.p);

    // a name that would go on behind its table
    Buf one = make_romfs((Entry[]){{"a.bin", "x"}}, 1);
    put32(&one, 0x1000 + 0x20, 32);
    write_file("base.romfs", one.p, one.n);
    write_text("mods/short/b.bin", "y");
    fd = open("base.romfs", O_RDONLY);
    CHECK(romfs_open(&r, fd, 0x1000, one.n - 0x1000) && !romfs_overlay(&r, "mods/short"));
    romfs_close(&r);
    close(fd);
    free(one.p);

    char big[70000];
    for (int i = 0; i < sizeof big; i++) {
        big[i] = 'a' + i % 23;
    }
    big[sizeof big - 1] = 0;
    write_text("mods/art/romfs/data/a.bin", "a longer file than the first one was");
    write_text("mods/art/romfs/data/deep/very/deep.bin", big);
    write_text("mods/art/romfs/SOUND/song.BCSTM", "da da"); // the card does not mind the case
    write_text("mods/art/romfs/sound/\xe6\x97\xa5\xc3\xa6.bin", "kana");
    write_text("mods/art/romfs/zero", "not any more");
    write_text("mods/art/romfs/hollow.bin", "");
    write_text("mods/art/romfs/.DS_Store", "junk");
    symlink("/etc/passwd", "mods/art/romfs/link.bin");
    for (int i = 0; i < 20; i++) {
        char path[64], text[32];
        snprintf(path, sizeof path, "mods/art/romfs/many/%02d.bin", i);
        snprintf(text, sizeof text, "number %d", i);
        write_text(path, text);
    }
    write_text("mods/zart/romfs/many/07.bin", "from the second mod");
    const char* lines = "mod\tart\tmods/art\nmod\tzart\tmods/zart\n";
    CHECK(start("plain.3ds", content(lines)) && load("plain.3ds") == 0x100000);
    u64 view = self(0, "");
    CHECK(view >> 56 == 1 && self(5, "") == view);
    CHECK(holds(view, "data/a.bin", "a longer file than the first one was"));
    CHECK(holds(view, "data/b.bin", "the second") && holds(view, "data/deep/c.bin", "far down"));
    CHECK(holds(view, "data/deep/very/deep.bin", big) && holds(view, "sound/Song.bcstm", "da da"));
    CHECK(holds(view, "sound/\xe6\x97\xa5\xc3\xa6.bin", "kana") && holds(view, "zero", "not any more"));
    CHECK(holds(view, "hollow.bin", "") && holds(view, ".DS_Store", nullptr) && holds(view, "link.bin", nullptr));
    for (int round = 0; round < 2; round++) { // more than are open at once
        for (int i = 0; i < 20; i++) {
            char path[64], text[32];
            snprintf(path, sizeof path, "many/%02d.bin", i);
            snprintf(text, sizeof text, "number %d", i);
            CHECK(holds(view, path, i == 7 ? "from the second mod" : text));
        }
    }
    int dirs, files;
    listed(view, &dirs, &files);
    CHECK(dirs == 6 && files == 5 + 23);
    // across the tables, the game's data, a gap and the mods in one go, and byte by byte
    u64 size = size_answer(view);
    u8* whole = malloc(size);
    CHECK(read_open(view, 0, size + 500) == size);
    memcpy(whole, &sys.virtmem[DATA], size);
    for (u64 at = 0; at < size; at += at < 0x3000 ? 1 : 997) {
        CHECK(read_open(view, at, 7) == (size - at < 7 ? size - at : 7));
        CHECK(!memcmp(&sys.virtmem[DATA], whole + at, size - at < 7 ? size - at : 7));
    }
    free(whole);

    // with an update, a mod's files are in both: a game may look in either
    char both[1024];
    snprintf(both, sizeof both, "%s%s", line("update", UPDATE, 1040, "update.cia"), lines);
    CHECK(start("plain.3ds", content(both)) && load("plain.3ds") == 0x100000);
    CHECK(self(0, "") != self(5, "") && holds(self(0, ""), "data/b.bin", "the second"));
    CHECK(holds(self(5, ""), "data/b.bin", "the second, mended"));
    for (u32 type = 0; type <= 5; type += 5) {
        CHECK(holds(self(type, ""), "data/a.bin", "a longer file than the first one was"));
    }

    char path[600] = "mods/deep/romfs";
    for (int i = 0; i < 18; i++) {
        strcat(path, "/d");
    }
    strcat(path, "/x");
    write_text(path, "x");
    CHECK(refused(content("mod\tdeep\tmods/deep\n"), "too many folders"));
    Buf code = make_code(1), bare = make_ncch((Game){GAME, "No files", nullptr, code});
    write_file("nofiles.cxi", bare.p, bare.n);
    CHECK(!start("nofiles.cxi", content("mod\tart\tmods/art\n")) && strstr(said, "the game's files can't be read"));
    free(code.p), free(bare.p);
}

static u64 hash_of(const char* rom, const char* lines) {
    CHECK(start(rom, lines ? content(lines) : nullptr));
    u64 hash = content_boot_hash();
    CHECK(hash && hash == content_boot_hash());
    return hash;
}

// a save point is only good for the program and the file tables it was made with
static void test_hash() {
    u64 plain = hash_of("plain.3ds", nullptr);
    CHECK(plain == hash_of("packed.3ds", nullptr) && plain == hash_of("game.cia", nullptr));
    CHECK(plain == hash_of("plain.3ds", line("extra", EXTRA, 16, "extra.cia")));
    u64 update = hash_of("plain.3ds", line("update", UPDATE, 1040, "update.cia"));
    u64 code = hash_of("plain.3ds", "mod\tips\tmods/ips\n");
    u64 files = hash_of("plain.3ds", "mod\tart\tmods/art\n");
    CHECK(update != plain && code != plain && files != plain && code != files && update != code);
    CHECK(files == hash_of("plain.3ds", "mod\tart\tmods/art\n"));
    CHECK(files != hash_of("plain.3ds", "mod\tart\tmods/art\nmod\tzart\tmods/zart\n"));
}

// The program is some megabytes: it goes once it has been used, and comes from the files again.
static void test_program_freed() {
    u8 part[4];
    Buf game = read_file("plain.3ds");
    write_file("gone.3ds", game.p, game.n);
    CHECK(start("gone.3ds", nullptr) && content_boot_hash());
    CHECK(content_code_read(0x100000, part, 4));
    content_program_free();
    CHECK(content_code_read(0x100000, part, 4));
    CHECK(start("gone.3ds", nullptr) && content_boot_hash());
    truncate("gone.3ds", 0x1000);
    CHECK(!content_code_read(0x100000, part, 4)); // the hash has not kept it
    write_file("gone.3ds", game.p, game.n);
    CHECK(start("gone.3ds", content(line("extra", EXTRA, 16, "extra.cia"))) && load("gone.3ds") == 0x100000);
    free(game.p);
}

// file tables that cannot be: everything before the files is read at the start, so it must not be the whole file
static void test_damaged_tables() {
    static const struct {
        u32 at, value;
    } lies[] = {{36, 0x7000'0000}, {36, (16 << 20) + 16}, {4, 0x7000'0000}, {8, 0xffff'fff0}, {32, 0x10'0000}};

    for (int i = 0; i < countof(lies) * 2; i++) {
        bool update = i % 2;
        Buf romfs = make_romfs(update_files, countof(update_files)), code = make_code(1);
        put32(&romfs, 0x1000 + lies[i / 2].at, lies[i / 2].value);
        Buf part = make_ncch(update ? (Game){UPDATE, "x", "x", code, .romfs = romfs} : (Game){EXTRA, .romfs = romfs});
        put32(&part, 0x1b4, 0x40'0000); // two gigabytes of files, as it says
        Buf cia = make_cia(update ? UPDATE : EXTRA, 16, (Part[]){{0, false, part}}, 1);
        write_file("tables.cia", cia.p, cia.n);
        CHECK(refused(content(line(update ? "update" : "extra", EXTRA, 16, "tables.cia")), "damaged: tables.cia"));
        free(romfs.p), free(code.p), free(part.p), free(cia.p);
    }
}

static void test_refused() {
    CHECK(refused("", "could not read"));
    CHECK(refused("rgds-content\t2\n", "not a content file"));
    CHECK(refused("rgds-content\t1\ntitle\t0004000000030800\n", "made for another game"));
    CHECK(refused(content("sound\tx\n"), "does not know: sound"));
    CHECK(refused(content("update\tzz\t1\tx\n"), "does not know: update"));
    CHECK(refused(content("update\t0004000E00030700\t1\t1\tx\n"), "does not know: update"));
    CHECK(refused(content(line("update", UPDATE, 1040, "missing.cia")), "could not open"));
    CHECK(refused(content(line("update", UPDATE, 1041, "update.cia")), "not the file it was"));
    CHECK(refused(content(line("update", UPDATE, 1040, "extra.cia")), "not for this game"));
    CHECK(refused(content(line("update", UPDATE, 1040, "locked.cia")), "encrypted"));
    CHECK(refused(content(line("extra", EXTRA + 0x100, 16, "extra.cia")), "not for this game"));
    CHECK(refused(content(line("extra", EXTRA, 16, "extra-locked.cia")), "encrypted"));
    char twice[1024];
    snprintf(twice, sizeof twice, "%s%s", line("extra", EXTRA, 16, "extra.cia"), line("extra", EXTRA, 16, "extra.cia"));
    CHECK(refused(content(twice), "too much extra content"));
    remove("content.tsv");
    CHECK(!open_quietly("plain.3ds")); // named, but not there
}

// Files cut short and files that lie. They may be refused or played as far as they go; they must not
// be read past their end (the sanitizer watches).
static int hostile;

static void try_file(const char* rom, const char* text) {
    if (start(rom, text) && load(rom) != -1u) {
        for (u32 type = 0; type <= 5; type += 5) {
            KSession* ses = open_self(type, "");
            for (u64 at = 0; ses && at < 0x4000; at += 0x700) {
                read_open(ses->arg, at, 0x900);
            }
        }
        u64 title = EXTRA;
        u64 archive = fs_open_archive(&sys, 0x2345678a, FSPATH_BINARY, &title);
        if (archive != -1ull) {
            KSession* ses = fs_open_file(&sys, archive, FSPATH_BINARY, (u32[5]){}, 20, 1);
            if (ses) {
                read_open(ses->arg, 0, 0x3000);
            }
        }
        answered = 0;
        am_questions(keep_answer);
        content_boot_hash();
    }
    hostile++;
}

static u32 dice(u32 below) {
    static u64 state = 88172645463325252;
    state ^= state << 13, state ^= state >> 7, state ^= state << 17;
    return state % below;
}

static void test_hostile(int rounds) {
    static const char* const names[] = {"game.cia",   "update.cia",  "extra.cia",         "plain.3ds",
                                        "packed.3ds", "whole.romfs", "mods/ips/code.ips", "mods/bps/exefs/code.bps"};
    int keep = dup(1), quiet = open("/dev/null", O_WRONLY);
    fflush(stdout);
    dup2(quiet, 1);
    write_text("mods/fuzz/romfs/data/a.bin", "laid over it");
    write_text("mods/fuzz/romfs/more/b.bin", "and one more");
    for (int i = 0; i < countof(names); i++) {
        Buf good = read_file(names[i]);
        const char* ext = strrchr(names[i], '.');
        for (int n = 0; n < rounds; n++) {
            Buf bad = {};
            put(&bad, 0, good.p, good.n);
            if (n < 12) {
                // cut: early ones in the headers, then anywhere
                static const u32 cuts[] = {0, 3, 0x1f, 0x200, 0x2020, 0x2500, 0x3000, 0x3300};
                size_t cut = n < countof(cuts) ? cuts[n] : dice(good.n);
                if (cut < bad.n) {
                    bad.n = cut;
                }
            } else {
                for (int k = 1 + dice(4); k--;) {
                    // the first kilobytes hold what lies about sizes and places
                    size_t at = dice(2) ? dice(good.n) : dice(good.n < 0x4000 ? good.n : 0x4000);
                    static const u8 evil[] = {0xff, 0x7f, 0x80, 0, 1};
                    if (dice(2)) {
                        bad.p[at] = evil[dice(countof(evil))];
                    } else {
                        for (int j = 0; j < 4 && at + j < bad.n; j++) {
                            bad.p[at + j] = dice(3) ? 0xff : dice(256);
                        }
                    }
                }
            }
            char file[32], lines[1024];
            snprintf(file, sizeof file, "bad%s", ext);
            if (!strcmp(ext, ".romfs")) {
                write_file(file, bad.p, bad.n);
                RomFS r;
                int fd = open(file, O_RDONLY);
                fflush(stderr);
                int err = dup(2);
                dup2(quiet, 2);
                if (romfs_open(&r, fd, 0x1000, good.n - 0x1000) && romfs_overlay(&r, "mods/fuzz/romfs") &&
                    romfs_seal(&r)) {
                    static u8 out[0x8000];
                    romfs_read(&r, 0, out, sizeof out);
                    romfs_read(&r, r.data, out, 0x1001);
                }
                romfs_close(&r);
                fflush(stderr);
                dup2(err, 2);
                close(err);
                close(fd);
                hostile++;
            } else if (!strcmp(ext, ".ips") || !strcmp(ext, ".bps")) {
                // the last sum is right, or nothing behind it would be reached
                if (ext[1] == 'b' && bad.n > 4) {
                    put32(&bad, bad.n - 4, crc(bad.p, bad.n - 4));
                }
                remove("mods/half/code.ips");
                remove("mods/half/code.bps");
                snprintf(lines, sizeof lines, "mods/half/code%s", ext);
                write_file(lines, bad.p, bad.n);
                try_file("plain.3ds", content("mod\thalf\tmods/half\n"));
            } else {
                write_file(file, bad.p, bad.n);
                if (i == 1 || i == 2) {
                    snprintf(lines, sizeof lines, "%smod\tfuzz\tmods/fuzz\n",
                             i == 1 ? line("update", UPDATE, 1040, file) : line("extra", EXTRA, 16, file));
                    try_file("plain.3ds", content(lines));
                } else {
                    try_file(file, n % 2 ? content("mod\tfuzz\tmods/fuzz\n") : nullptr);
                }
            }
            free(bad.p);
        }
        free(good.p);
    }
    fflush(stdout);
    dup2(keep, 1);
    close(keep);
    close(quiet);
}

#endif

int main(int argc, char** argv) {
#ifndef BEFORE
    if (argc == 1 || !strcmp(argv[1], "fuzz")) {
        make_games(make_code(1), make_code(90));
        test_plain();
        test_update();
        test_extra();
        test_code_mods();
        test_files();
        test_hash();
        test_program_freed();
        test_damaged_tables();
        test_refused();
        test_hostile(argc > 2 ? atoi(argv[2]) : 60);
        content_close();
        printf("%d checks, %d broken files\n", checks, hostile);
        return 0;
    }
    if (!strcmp(argv[1], "start")) { // GAME CONTENT, as the runtime wrote it
        Buf text = read_file(argv[3]);
        text.p[text.n] = 0;
        bool ok = start(argv[2], (char*)text.p) && load(argv[2]) == 0x100000;
        printf("%s%s", said, ok ? "started\n" : "");
        ok = ok && holds(self(5, ""), "data/b.bin", "the second, mended") &&
             holds(self(0, ""), "data/a.bin", "a longer file than the first one was") && content_extra((u32)EXTRA, 9);
        return !ok;
    }
    if (!strcmp(argv[1], "games")) { // test_content_states.sh: the same games around a program that runs
        make_games(read_file(argv[2]), read_file(argv[3]));
        return 0;
    }
#endif
    show_plain(argv[2]);
    return 0;
}
