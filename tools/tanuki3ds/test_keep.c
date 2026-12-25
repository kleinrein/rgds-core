// A save point in place before the card has it all: every way it can end (rgds_keep.h).
#include <assert.h>

#include "rgds_keep.h"

static char path[600], before[640], pending[640];

static size_t state(const char* to, char what, size_t cut) {
    enum { N = 3 << 20 };
    char *text = malloc(N), *packed = malloc(ZSTD_compressBound(N));
    unsigned x = 1;
    for (int i = 0; i < N; i++) text[i] = i % 3 ? what : (char) ((x = x * 1103515245 + 12345) >> 16);
    ZSTD_CCtx* c = ZSTD_createCCtx();
    ZSTD_CCtx_setParameter(c, ZSTD_c_checksumFlag, 1);
    size_t n = ZSTD_compress2(c, packed, ZSTD_compressBound(N), text, N);
    ZSTD_freeCCtx(c);
    FILE* f = fopen(to, "wb");
    char head[KEEP_HEADER] = "T3DSSTAT";
    head[19] = what; // tells the files apart
    fwrite(head, sizeof head, 1, f);
    fwrite(packed, 1, cut ? n - cut : n, f);
    if (cut) for (size_t i = 0; i < cut; i++) fputc(0, f); // the size got to the card, its end did not
    fclose(f);
    free(text);
    free(packed);
    return n;
}

static char who(const char* p) {
    char head[KEEP_HEADER];
    FILE* f = fopen(p, "rb");
    if (!f) return 0;
    char got = fread(head, sizeof head, 1, f) == 1 ? head[19] : '-';
    fclose(f);
    return got;
}

static int swap(char what, size_t cut) {
    state(pending, what, cut);
    int fd = open(pending, O_RDONLY);
    assert(keep_swap(pending, path) && who(path) == what && !who(pending));
    return fd;
}

static void gone(void) {
    for (int i = 0; i < 100 && !access(before, F_OK); i++) usleep(50000);
    assert(access(before, F_OK));
}

static void clean(void) { unlink(path), unlink(before), unlink(pending); }

int main(int argc, char** argv) {
    if (keep_asked(argc, argv)) return !keep_wait(argv[2], 0);
    char dir[] = "/tmp/keepXXXXXX";
    assert(mkdtemp(dir));
    snprintf(path, sizeof path, "%s/auto-rgds-play.dss", dir);
    snprintf(before, sizeof before, "%s.before", path);
    snprintf(pending, sizeof pending, "%s.pending", path);

    // the first save point ever, then another
    int a = swap('a', 0);
    assert(who(before) == '-');
    assert(keep_wait(path, a) && who(path) == 'a' && access(before, F_OK));
    int b = swap('b', 0);
    assert(who(before) == 'a');
    // a third before the second is on the card: the first stays, and the second's process leaves it alone
    int c = swap('c', 0);
    assert(who(before) == 'a' && keep_wait(path, b) && who(before) == 'a' && who(path) == 'c');
    assert(keep_wait(path, c) && access(before, F_OK) && who(path) == 'c');

    // power went: the new one is whole, broken, broken with none before it, or missing
    swap('d', 0);
    assert(!keep_check(path) && who(path) == 'd');
    gone();
    swap('e', 9);
    assert(keep_check(path) && who(path) == 'd' && access(before, F_OK));
    swap('e', 3000);
    assert(keep_check(path) && who(path) == 'd');
    swap('e', 0), unlink(path);
    assert(keep_check(path) && who(path) == 'd' && access(before, F_OK));
    clean();
    swap('f', 1);
    assert(keep_check(path) && access(path, F_OK) && access(before, F_OK));
    assert(!keep_check(path));

    // deleted by the player meanwhile: it does not come back
    clean();
    keep_wait(path, swap('g', 0));
    int h = swap('h', 0);
    unlink(path);
    keep_wait(path, h);
    assert(access(path, F_OK) && access(before, F_OK));

    // a save that never got written changes nothing
    state(path, 'i', 0);
    assert(!keep_swap(pending, path) && who(path) == 'i' && access(before, F_OK));
    unlink(path);
    assert(!keep_swap(pending, path) && access(path, F_OK) && access(before, F_OK));

#ifdef __linux__
    // the process of its own: done without us, and nothing of ours open in it
    int ends[2];
    assert(!pipe(ends));
    state(path, 'i', 0);
    int j = swap('j', 0);
    assert(keep_finish(path, j));
    close(ends[1]);
    char byte;
    assert(read(ends[0], &byte, 1) == 0);
    gone();
    assert(who(path) == 'j');
#endif
    clean();
    rmdir(dir);
    puts("keep: ok");
}
