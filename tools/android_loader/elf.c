// Maps bionic-linked arm64 libraries and resolves their imports. The host's own ld.so never sees them.
#include "loader.h"
#include <dlfcn.h>
#include <elf.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <unistd.h>

#define ANDROID_RELA 0x60000011
#define ANDROID_RELASZ 0x60000012
#define ANDROID_RELR 0x6fffe000
#define ANDROID_RELRSZ 0x6fffe001
#define RELR 36
#define RELRSZ 35

struct Module {
    char* name;
    uint8_t* base;
    size_t span;
    Elf64_Phdr* phdr;
    int phnum;
    Elf64_Sym* symbols;
    size_t symbol_count;
    const char* strings;
    Elf64_Dyn* dynamic;
};

static Module* modules[32];
static int module_count;
bool audit;

static uint64_t dynamic(Module* m, int64_t tag) {
    for (Elf64_Dyn* d = m->dynamic; d->d_tag != DT_NULL; d++) {
        if (d->d_tag == tag) {
            return d->d_un.d_val;
        }
    }
    return 0;
}

static size_t count_symbols(Module* m) {
    if (dynamic(m, DT_HASH)) {
        return ((uint32_t*)(m->base + dynamic(m, DT_HASH)))[1];
    }
    if (!dynamic(m, DT_GNU_HASH)) {
        return 0;
    }
    uint32_t* hash = (uint32_t*)(m->base + dynamic(m, DT_GNU_HASH));
    uint32_t *buckets = hash + 4 + hash[2] * 2, *chain = buckets + hash[0], last = 0;
    for (uint32_t i = 0; i < hash[0]; i++) {
        last = buckets[i] > last ? buckets[i] : last;
    }
    if (last < hash[1]) {
        return hash[1];
    }
    while (!(chain[last - hash[1]] & 1)) {
        last++;
    }
    return last + 1;
}

Module* module_load(const char* name, const uint8_t* file, size_t size) {
    const Elf64_Ehdr* head = (const Elf64_Ehdr*)file;
    if (size < sizeof(*head) || memcmp(head->e_ident, ELFMAG, SELFMAG) || head->e_ident[EI_CLASS] != ELFCLASS64 ||
        head->e_machine != EM_AARCH64 || head->e_type != ET_DYN ||
        head->e_phoff + head->e_phnum * sizeof(Elf64_Phdr) > size) {
        die("%s is not an arm64-v8a library", name);
    }
    if (module_count == COUNT(modules)) {
        die("too many libraries");
    }
    Module* m = modules[module_count++] = calloc(1, sizeof(*m));
    m->name = strdup(name);
    m->phnum = head->e_phnum;
    m->phdr = malloc(m->phnum * sizeof(Elf64_Phdr));
    memcpy(m->phdr, file + head->e_phoff, m->phnum * sizeof(Elf64_Phdr));
    size_t page = (size_t)sysconf(_SC_PAGESIZE), align = 0x10000;
    for (int i = 0; i < m->phnum; i++) {
        Elf64_Phdr* p = &m->phdr[i];
        if (p->p_type == PT_TLS && p->p_memsz) {
            die("%s uses ELF TLS (built for Android 10+ only): not supported yet", name);
        }
        if (p->p_type == PT_LOAD) {
            if (p->p_offset + p->p_filesz > size || p->p_filesz > p->p_memsz) {
                die("%s is cut short", name);
            }
            m->span = p->p_vaddr + p->p_memsz > m->span ? p->p_vaddr + p->p_memsz : m->span;
        }
    }
    m->span = (m->span + page - 1) & -page;
    uint8_t* area = mmap(NULL, m->span + align, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (area == MAP_FAILED) {
        die("%s: no memory", name);
    }
    m->base = (uint8_t*)(((uintptr_t)area + align - 1) & -align);
    for (int i = 0; i < m->phnum; i++) {
        Elf64_Phdr* p = &m->phdr[i];
        if (p->p_type == PT_LOAD) {
            memcpy(m->base + p->p_vaddr, file + p->p_offset, p->p_filesz);
        } else if (p->p_type == PT_DYNAMIC) {
            m->dynamic = (Elf64_Dyn*)(m->base + p->p_vaddr);
        }
    }
    if (!m->dynamic) {
        die("%s has no dynamic section", name);
    }
    m->symbols = (Elf64_Sym*)(m->base + dynamic(m, DT_SYMTAB));
    m->strings = (const char*)(m->base + dynamic(m, DT_STRTAB));
    m->symbol_count = count_symbols(m);
    return m;
}

void* module_symbol(Module* m, const char* name) {
    for (size_t i = 1; i < m->symbol_count; i++) {
        Elf64_Sym* s = &m->symbols[i];
        if (s->st_shndx && ELF64_ST_BIND(s->st_info) != STB_LOCAL && !strcmp(m->strings + s->st_name, name)) {
            return m->base + s->st_value;
        }
    }
    return NULL;
}

void* guest_symbol(const char* name) {
    void* found = NULL;
    for (int i = 0; i < module_count && !found; i++) {
        found = module_symbol(modules[i], name);
    }
    return found;
}

int guest_iterate(int (*callback)(struct dl_phdr_info*, size_t, void*), void* data) {
    int result = 0;
    for (int i = 0; i < module_count && !result; i++) {
        Module* m = modules[i];
        struct dl_phdr_info info = {.dlpi_addr = (Elf64_Addr)m->base,
                                    .dlpi_name = m->name,
                                    .dlpi_phdr = m->phdr,
                                    .dlpi_phnum = (Elf64_Half)m->phnum,
                                    .dlpi_adds = (unsigned)module_count};
        result = callback(&info, sizeof(info), data);
    }
    return result;
}

static long stub_fatal(const char* name) {
    die("the app called %s, which this loader does not have", name);
}

static long stub_quiet(const char* name) {
    static const char* seen[256];
    for (size_t i = 0; i < COUNT(seen); i++) {
        if (seen[i] == name) {
            return 0;
        }
        if (!seen[i]) {
            seen[i] = name;
            SAY("answered 0: %s", name);
            break;
        }
    }
    return 0;
}

void* make_stub(const char* name, bool fatal) {
    static uint32_t* page;
    static size_t used;
    size_t size = 64 * 1024;
    if (!page || used + 32 > size) {
        page = mmap(NULL, size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        used = 0;
        if (page == MAP_FAILED) {
            die("no memory for stubs");
        }
    }
    uint32_t* code = page + used / 4;
    used += 32;
    code[0] = 0x58000080; // ldr x0, name
    code[1] = 0x580000b0; // ldr x16, handler
    code[2] = 0xd61f0200; // br x16
    code[3] = 0xd503201f; // nop
    void* handler = fatal ? (void*)stub_fatal : (void*)stub_quiet;
    name = strdup(name);
    memcpy(code + 4, &name, 8);
    memcpy(code + 6, &handler, 8);
    __builtin___clear_cache((char*)code, (char*)(code + 8));
    return code;
}

void* resolve(const char* name) {
    void* found = shim_symbol(name);
    found = found ? found : guest_symbol(name);
    return found || abi_differs(name) ? found : dlsym(RTLD_DEFAULT, name);
}

static void* import(Module* m, uint32_t index) {
    Elf64_Sym* s = &m->symbols[index];
    if (!index) {
        return NULL;
    }
    if (s->st_shndx) {
        return m->base + s->st_value;
    }
    const char* name = m->strings + s->st_name;
    void* found = resolve(name);
    if (audit) {
        void* shim = shim_symbol(name);
        SAY("import %-8s %s",
            found               ? shim                 ? "shim"
                                  : guest_symbol(name) ? "app"
                                                       : "host"
            : abi_differs(name) ? "ABI"
                                : "MISSING",
            name);
    }
    if (!found && ELF64_ST_BIND(s->st_info) != STB_WEAK) {
        found = make_stub(name, true);
    }
    return found;
}

static void relocate(Module* m, uint64_t offset, uint64_t info, int64_t addend, void** cache) {
    uint64_t* where = (uint64_t*)(m->base + offset);
    uint32_t type = ELF64_R_TYPE(info), index = ELF64_R_SYM(info);
    if (offset + 8 > m->span || index >= m->symbol_count + !index) {
        die("%s: relocation outside the library", m->name);
    }
    if (type == R_AARCH64_RELATIVE) {
        *where = (uint64_t)m->base + (uint64_t)addend;
    } else if (type == R_AARCH64_GLOB_DAT || type == R_AARCH64_JUMP_SLOT || type == R_AARCH64_ABS64) {
        if (!cache[index]) {
            cache[index] = import(m, index);
        }
        *where = cache[index] ? (uint64_t)cache[index] + (uint64_t)addend : 0;
    } else if (type == R_AARCH64_IRELATIVE) {
        *where = ((uint64_t (*)(uint64_t))(m->base + addend))(getauxval(AT_HWCAP));
    } else if (type != R_AARCH64_NONE) {
        die("%s: relocation type %u", m->name, type);
    }
}

static int64_t sleb(const uint8_t** at) {
    uint64_t value = 0;
    int shift = 0;
    uint8_t byte;
    do {
        byte = *(*at)++;
        value |= (uint64_t)(byte & 127) << shift;
        shift += 7;
    } while (byte & 128 && shift < 64);
    return (int64_t)(shift < 64 && byte & 64 ? value | -(1ull << shift) : value);
}

// Android's packed relocations ("APS2", lld --pack-dyn-relocs=android)
static void relocate_packed(Module* m, const uint8_t* at, void** cache) {
    if (memcmp(at, "APS2", 4)) {
        die("%s: unknown packed relocations", m->name);
    }
    at += 4;
    int64_t left = sleb(&at), addend = 0;
    uint64_t offset = (uint64_t)sleb(&at), info = 0, step = 0;
    while (left > 0) {
        int64_t size = sleb(&at), flags = sleb(&at); // 1 same info, 2 same offset step, 4 same addend, 8 has addend
        if (flags & 2) {
            step = (uint64_t)sleb(&at);
        }
        if (flags & 1) {
            info = (uint64_t)sleb(&at);
        }
        if ((flags & 12) == 12) {
            addend += sleb(&at);
        } else if (!(flags & 8)) {
            addend = 0;
        }
        if (size <= 0) {
            die("%s: damaged packed relocations", m->name);
        }
        for (int64_t i = 0; i < size; i++) {
            offset += flags & 2 ? step : (uint64_t)sleb(&at);
            info = flags & 1 ? info : (uint64_t)sleb(&at);
            addend += (flags & 12) == 8 ? sleb(&at) : 0;
            relocate(m, offset, info, addend, cache);
        }
        left -= size;
    }
}

static void relocate_relr(Module* m, const uint64_t* at, size_t count) {
    uint64_t* where = NULL;
    for (size_t i = 0; i < count; i++) {
        if (!(at[i] & 1)) {
            where = (uint64_t*)(m->base + at[i]);
            *where++ += (uint64_t)m->base;
        } else {
            for (int bit = 0; bit < 63; bit++) {
                if (at[i] >> (bit + 1) & 1) {
                    where[bit] += (uint64_t)m->base;
                }
            }
            where += 63;
        }
    }
}

void module_link(Module* m) {
    void** cache = calloc(m->symbol_count + 1, sizeof(void*));
    for (int tag = 0; tag < 2; tag++) {
        relocate_relr(m, (uint64_t*)(m->base + dynamic(m, tag ? ANDROID_RELR : RELR)),
                      dynamic(m, tag ? ANDROID_RELRSZ : RELRSZ) / 8);
        Elf64_Rela* r = (Elf64_Rela*)(m->base + dynamic(m, tag ? DT_JMPREL : DT_RELA));
        for (size_t i = dynamic(m, tag ? DT_PLTRELSZ : DT_RELASZ) / sizeof(*r); i--; r++) {
            relocate(m, r->r_offset, r->r_info, r->r_addend, cache);
        }
    }
    if (dynamic(m, ANDROID_RELASZ)) {
        relocate_packed(m, m->base + dynamic(m, ANDROID_RELA), cache);
    }
    free(cache);
    size_t page = (size_t)sysconf(_SC_PAGESIZE);
    for (int i = 0; i < m->phnum; i++) {
        Elf64_Phdr* p = &m->phdr[i];
        if (p->p_type != PT_LOAD || p->p_flags & PF_W) {
            continue;
        }
        uint8_t* start = m->base + (p->p_vaddr & -page);
        uint8_t* end = m->base + ((p->p_vaddr + p->p_memsz + page - 1) & -page);
        __builtin___clear_cache((char*)start, (char*)end);
        if (mprotect(start, (size_t)(end - start), PROT_READ | (p->p_flags & PF_X ? PROT_EXEC : 0))) {
            die("%s: cannot protect its code", m->name);
        }
    }
}

void module_start(Module* m) {
    if (dynamic(m, DT_INIT)) {
        ((void (*)(void))(m->base + dynamic(m, DT_INIT)))();
    }
    void (**start)(void) = (void (**)(void))(m->base + dynamic(m, DT_INIT_ARRAY));
    for (size_t i = 0; i < dynamic(m, DT_INIT_ARRAYSZ) / 8; i++) {
        if (start[i] && (intptr_t)start[i] != -1) {
            start[i]();
        }
    }
}
