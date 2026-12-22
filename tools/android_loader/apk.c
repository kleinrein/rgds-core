// The part of ZIP an APK uses: stored and deflated entries, found through the central directory.
#include "loader.h"
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

typedef struct {
    char* name;
    uint32_t packed, size, offset;
    uint16_t method;
} Entry;

struct Apk {
    const uint8_t* data;
    size_t size;
    Entry* entries;
    int count;
};

static uint16_t u16(const uint8_t* p) {
    return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t u32(const uint8_t* p) {
    return u16(p) | (uint32_t)u16(p + 2) << 16;
}

Apk* apk_open(const char* path) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    struct stat info;
    if (fd < 0 || fstat(fd, &info) || info.st_size < 22) {
        die("cannot read %s", path);
    }
    Apk* apk = calloc(1, sizeof(*apk));
    apk->size = (size_t)info.st_size;
    apk->data = mmap(NULL, apk->size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (apk->data == MAP_FAILED) {
        die("cannot map %s", path);
    }
    size_t end = apk->size - 22;
    while (u32(apk->data + end) != 0x06054b50) {
        if (!end || apk->size - end > 65557) {
            die("%s is not an APK", path);
        }
        end--;
    }
    int total = u16(apk->data + end + 10);
    size_t at = u32(apk->data + end + 16);
    apk->entries = calloc((size_t)total + 1, sizeof(Entry));
    for (int i = 0; i < total; i++) {
        if (at + 46 > apk->size || u32(apk->data + at) != 0x02014b50) {
            die("%s has a damaged directory", path);
        }
        const uint8_t* p = apk->data + at;
        size_t name = u16(p + 28), next = 46 + name + u16(p + 30) + u16(p + 32);
        if (at + next > apk->size) {
            die("%s has a damaged directory", path);
        }
        apk->entries[apk->count++] =
            (Entry){strndup((const char*)p + 46, name), u32(p + 20), u32(p + 24), u32(p + 42), u16(p + 10)};
        at += next;
    }
    return apk;
}

const char* apk_find(Apk* apk, const char* prefix, const char* suffix, int index) {
    for (int i = 0; i < apk->count; i++) {
        const char* name = apk->entries[i].name;
        size_t length = strlen(name), tail = strlen(suffix);
        if (!strncmp(name, prefix, strlen(prefix)) && length >= tail && !strcmp(name + length - tail, suffix) &&
            !index--) {
            return name;
        }
    }
    return NULL;
}

void* apk_read(Apk* apk, const char* name, size_t* size) {
    for (int i = 0; i < apk->count; i++) {
        Entry* entry = &apk->entries[i];
        if (strcmp(entry->name, name)) {
            continue;
        }
        size_t at = entry->offset;
        if (at + 30 > apk->size) {
            die("%s: damaged entry", name);
        }
        at += 30u + u16(apk->data + at + 26) + u16(apk->data + at + 28);
        if (at + entry->packed > apk->size) {
            die("%s: damaged entry", name);
        }
        uint8_t* out = malloc((size_t)entry->size + 1);
        if (!out) {
            die("%s: no memory", name);
        }
        if (!entry->method && entry->packed == entry->size) {
            memcpy(out, apk->data + at, entry->size);
        } else {
            z_stream z = {.next_in = (Bytef*)(apk->data + at),
                          .avail_in = entry->packed,
                          .next_out = out,
                          .avail_out = entry->size};
            if (entry->method != 8 || inflateInit2(&z, -15) != Z_OK || inflate(&z, Z_FINISH) != Z_STREAM_END ||
                z.total_out != entry->size) {
                die("%s: cannot unpack", name);
            }
            inflateEnd(&z);
        }
        out[entry->size] = 0;
        *size = entry->size;
        return out;
    }
    return NULL;
}
