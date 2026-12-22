// bionic's C library on glibc. Most calls match on arm64 and go straight to the host; these are the ones whose types,
// constants or symbols differ. A name in `different` without a shim is refused, never passed to glibc by mistake.
#include "loader.h"
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// bionic code reads its stack guard at TPIDR_EL0+40. glibc keeps 16 bytes at TPIDR_EL0 and puts the program's own TLS
// next, so this (the program's only TLS variable) owns bionic's slots 2-9. main() checks the address.
_Alignas(16) __thread void* bionic_slots[8];

static int* b_errno(void) {
    return &errno;
}

// stdio before Android 6 (API 23): stdin, stdout and stderr are elements of __sF, 152 bytes each
static char guest_files[3][152];

static FILE* host_file(void* file) {
    for (int i = 0; i < 3; i++) {
        if (file == guest_files[i]) {
            return i == 2 ? stderr : i ? stdout : stdin;
        }
    }
    return file;
}

static int b_vfprintf(void* f, const char* format, va_list args) {
    return vfprintf(host_file(f), format, args);
}

static int b_fprintf(void* f, const char* format, ...) {
    va_list args;
    va_start(args, format);
    int result = vfprintf(host_file(f), format, args);
    va_end(args);
    return result;
}

static int b_fputc(int c, void* f) {
    return fputc(c, host_file(f));
}

static int b_fputs(const char* s, void* f) {
    return fputs(s, host_file(f));
}

static size_t b_fwrite(const void* p, size_t size, size_t count, void* f) {
    return fwrite(p, size, count, host_file(f));
}

static int b_fflush(void* f) {
    return fflush(f ? host_file(f) : NULL);
}

static void b_assert2(const char* file, int line, const char* function, const char* what) {
    die("assertion failed in the app: %s:%d %s: %s", file, line, function, what);
}

static void b_abort_message(const char* message) {
    SAY("abort message: %s", message);
}

static int b_atexit(void* f, void* arg, void* dso) {
    (void)f, (void)arg, (void)dso;
    return 0; // Android kills apps; their destructors never run
}

static int b_log_print(int priority, const char* tag, const char* format, ...) {
    char line[1024];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    SAY("%c/%s: %s", "??VDIWEF"[priority & 7], tag, line);
    return 1;
}

static int b_log_write(int priority, const char* tag, const char* text) {
    return b_log_print(priority, tag, "%s", text);
}

static void* b_dlopen(const char* name, int flags) {
    (void)name, (void)flags;
    return (void*)resolve; // one namespace: every library the app may open is already here
}

static void* b_dlsym(void* handle, const char* name) {
    (void)handle;
    return resolve(name);
}

static int b_dlclose(void* handle) {
    (void)handle;
    return 0;
}

static char* b_dlerror(void) {
    return "symbol not found";
}

static size_t b_strlen_chk(const char* s, size_t size) {
    size_t length = strlen(s);
    if (length >= size) {
        die("string longer than its buffer in the app");
    }
    return length;
}

static int b_property_get(const char* name, char* value) {
    (void)name;
    *value = 0;
    return 0;
}

static int b_strerror_r(int error, char* buffer, size_t size) {
    snprintf(buffer, size, "%s", strerror(error));
    return 0;
}

static long b_sysconf(int name) {
    switch (name) { // bionic's numbers are not glibc's
    case 6:
        return sysconf(_SC_CLK_TCK);
    case 39:
    case 40:
        return sysconf(_SC_PAGESIZE);
    case 96:
        return sysconf(_SC_NPROCESSORS_CONF);
    case 97:
        return sysconf(_SC_NPROCESSORS_ONLN);
    case 98:
        return sysconf(_SC_PHYS_PAGES);
    case 99:
        return sysconf(_SC_AVPHYS_PAGES);
    }
    SAY("sysconf(%d) not known", name);
    return -1;
}

// bionic's locks are smaller than glibc's (mutex 40 bytes against 48), so the app's memory holds a pointer to ours. They
// are also aligned to 4 bytes only: the pointer goes in the first aligned 8. A value too low to be a pointer is a static
// initializer: 0, or a mutex type in bits 14-15 of the first word.
static _Atomic(uintptr_t)* slot_of(void* guest) {
    return (_Atomic(uintptr_t)*)(((uintptr_t)guest + 7) & ~(uintptr_t)7);
}

static void unset(void* guest) {
    *(uint32_t*)guest = 0;
    *slot_of(guest) = 0;
}

static void* box(void* guest, size_t size) {
    _Atomic(uintptr_t)* slot = slot_of(guest);
    uintptr_t value = *slot;
    if (value > 0xffff) {
        return (void*)value;
    }
    uint32_t type = (void*)slot == guest ? (uint32_t)value : *(uint32_t*)guest;
    pthread_mutex_t* made = calloc(1, size);
    if (type) {
        pthread_mutexattr_t attr;
        pthread_mutexattr_init(&attr);
        pthread_mutexattr_settype(&attr, (int)(type >> 14)); // both libraries: 1 recursive, 2 error check
        pthread_mutex_init(made, &attr);
    }
    if (!atomic_compare_exchange_strong(slot, &value, (uintptr_t)made)) {
        free(made);
        return (void*)value;
    }
    return made;
}

static int unbox(void* guest, int (*destroy)(void*)) {
    uintptr_t value = atomic_exchange(slot_of(guest), 0);
    int result = 0;
    if (value > 0xffff) {
        result = destroy((void*)value);
        free((void*)value);
    }
    return result;
}

#define MUTEX(m) ((pthread_mutex_t*)box(m, sizeof(pthread_mutex_t)))
#define COND(c) ((pthread_cond_t*)box(c, sizeof(pthread_cond_t)))
#define RWLOCK(l) ((pthread_rwlock_t*)box(l, sizeof(pthread_rwlock_t)))
#define SEM(s) ((sem_t*)box(s, sizeof(sem_t)))

static int b_mutex_init(void* m, const pthread_mutexattr_t* attr) {
    unset(m);
    return pthread_mutex_init(MUTEX(m), attr);
}

static int b_mutex_destroy(void* m) {
    return unbox(m, (int (*)(void*))pthread_mutex_destroy);
}

static int b_mutex_lock(void* m) {
    return pthread_mutex_lock(MUTEX(m));
}

static int b_mutex_trylock(void* m) {
    return pthread_mutex_trylock(MUTEX(m));
}

static int b_mutex_unlock(void* m) {
    return pthread_mutex_unlock(MUTEX(m));
}

static int b_cond_init(void* c, const long* attr) {
    pthread_condattr_t host;
    pthread_condattr_init(&host);
    pthread_condattr_setclock(&host, attr && *attr & 2 ? CLOCK_MONOTONIC : CLOCK_REALTIME);
    unset(c);
    return pthread_cond_init(COND(c), &host);
}

static int b_condattr_init(long* attr) {
    *attr = 0;
    return 0;
}

static int b_condattr_setclock(long* attr, clockid_t clock) {
    *attr = (*attr & ~2) | (clock == CLOCK_MONOTONIC ? 2 : 0);
    return 0;
}

static int b_cond_destroy(void* c) {
    return unbox(c, (int (*)(void*))pthread_cond_destroy);
}

static int b_cond_wait(void* c, void* m) {
    return pthread_cond_wait(COND(c), MUTEX(m));
}

static int b_cond_timedwait(void* c, void* m, const struct timespec* until) {
    return pthread_cond_timedwait(COND(c), MUTEX(m), until);
}

static int b_cond_signal(void* c) {
    return pthread_cond_signal(COND(c));
}

static int b_cond_broadcast(void* c) {
    return pthread_cond_broadcast(COND(c));
}

static int b_rwlock_init(void* l, const void* attr) {
    (void)attr;
    unset(l);
    return 0;
}

static int b_rwlock_destroy(void* l) {
    return unbox(l, (int (*)(void*))pthread_rwlock_destroy);
}

static int b_rwlock_rdlock(void* l) {
    return pthread_rwlock_rdlock(RWLOCK(l));
}

static int b_rwlock_wrlock(void* l) {
    return pthread_rwlock_wrlock(RWLOCK(l));
}

static int b_rwlock_unlock(void* l) {
    return pthread_rwlock_unlock(RWLOCK(l));
}

static int b_sem_init(void* s, int shared, unsigned value) {
    unset(s);
    return sem_init(SEM(s), shared, value);
}

static int b_sem_destroy(void* s) {
    return unbox(s, (int (*)(void*))sem_destroy);
}

static int b_sem_post(void* s) {
    return sem_post(SEM(s));
}

static int b_sem_wait(void* s) {
    return sem_wait(SEM(s));
}

static int b_sem_trywait(void* s) {
    return sem_trywait(SEM(s));
}

// pthread_attr_t: 56 bytes in bionic, 64 in glibc. Only what threads here use is kept.
typedef struct {
    size_t stack;
    int detached;
} GuestAttr;

static int b_attr_init(GuestAttr* attr) {
    *attr = (GuestAttr){0};
    return 0;
}

static int b_attr_destroy(GuestAttr* attr) {
    (void)attr;
    return 0;
}

static int b_attr_setdetachstate(GuestAttr* attr, int detached) {
    attr->detached = detached;
    return 0;
}

static int b_attr_setstacksize(GuestAttr* attr, size_t size) {
    attr->stack = size;
    return 0;
}

static int b_create(pthread_t* thread, const GuestAttr* guest, void* (*run)(void*), void* arg) {
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    // bionic's default is 1 MB; glibc's 8 MB is only address space
    pthread_attr_setstacksize(&attr, guest && guest->stack > 256 * 1024 ? guest->stack : 1024 * 1024);
    pthread_attr_setdetachstate(&attr, guest && guest->detached ? PTHREAD_CREATE_DETACHED : PTHREAD_CREATE_JOINABLE);
    int result = pthread_create(thread, &attr, run, arg);
    pthread_attr_destroy(&attr);
    return result;
}

#define S(name, function) {name, (void*)(function)}
const Shim bionic_shims[] = {
    S("__errno", b_errno),
    S("__sF", guest_files),
    S("fprintf", b_fprintf),
    S("vfprintf", b_vfprintf),
    S("fputc", b_fputc),
    S("fputs", b_fputs),
    S("fwrite", b_fwrite),
    S("fflush", b_fflush),
    S("__assert2", b_assert2),
    S("android_set_abort_message", b_abort_message),
    S("__cxa_atexit", b_atexit),
    S("__cxa_finalize", b_dlclose),
    S("__android_log_print", b_log_print),
    S("__android_log_write", b_log_write),
    S("dlopen", b_dlopen),
    S("dlsym", b_dlsym),
    S("dlclose", b_dlclose),
    S("dlerror", b_dlerror),
    S("dl_iterate_phdr", guest_iterate),
    S("__strlen_chk", b_strlen_chk),
    S("__system_property_get", b_property_get),
    S("strerror_r", b_strerror_r),
    S("sysconf", b_sysconf),
    S("pthread_mutex_init", b_mutex_init),
    S("pthread_mutex_destroy", b_mutex_destroy),
    S("pthread_mutex_lock", b_mutex_lock),
    S("pthread_mutex_trylock", b_mutex_trylock),
    S("pthread_mutex_unlock", b_mutex_unlock),
    S("pthread_cond_init", b_cond_init),
    S("pthread_condattr_init", b_condattr_init),
    S("pthread_condattr_destroy", b_dlclose),
    S("pthread_condattr_setclock", b_condattr_setclock),
    S("pthread_cond_destroy", b_cond_destroy),
    S("pthread_cond_wait", b_cond_wait),
    S("pthread_cond_timedwait", b_cond_timedwait),
    S("pthread_cond_signal", b_cond_signal),
    S("pthread_cond_broadcast", b_cond_broadcast),
    S("pthread_rwlock_init", b_rwlock_init),
    S("pthread_rwlock_destroy", b_rwlock_destroy),
    S("pthread_rwlock_rdlock", b_rwlock_rdlock),
    S("pthread_rwlock_wrlock", b_rwlock_wrlock),
    S("pthread_rwlock_unlock", b_rwlock_unlock),
    S("sem_init", b_sem_init),
    S("sem_destroy", b_sem_destroy),
    S("sem_post", b_sem_post),
    S("sem_wait", b_sem_wait),
    S("sem_trywait", b_sem_trywait),
    S("pthread_attr_init", b_attr_init),
    S("pthread_attr_destroy", b_attr_destroy),
    S("pthread_attr_setdetachstate", b_attr_setdetachstate),
    S("pthread_attr_setstacksize", b_attr_setstacksize),
    S("pthread_create", b_create),
    {0},
};

bool abi_differs(const char* name) {
    static const char* const different[] = {
        "pthread_attr_",
        "pthread_mutex_",
        "pthread_cond_",
        "pthread_condattr_",
        "pthread_rwlock_",
        "pthread_getattr_np",
        "sem_",
        "setjmp",
        "_setjmp",
        "sigsetjmp",
        "longjmp",
        "_longjmp",
        "siglongjmp",
        "sigaction",
        "sigprocmask",
        "pthread_sigmask",
        "sigemptyset",
        "sigfillset",
        "sigaddset",
        "sigsuspend",
        "getaddrinfo",
        "freeaddrinfo",
        "strerror_r",
        "sysconf",
        "pathconf",
        "fts_",
        "regcomp",
        "regexec",
        "glob",
        "getpwnam",
        "getpwuid",
        "mallinfo",
        "_ctype_",
        "__sF",
        "wordexp",
        "localeconv",
    };
    for (size_t i = 0; i < COUNT(different); i++) {
        size_t length = strlen(different[i]);
        // an entry ending in _ covers the family
        if (different[i][length - 1] == '_' && *different[i] != '_' ? !strncmp(name, different[i], length)
                                                                    : !strcmp(name, different[i])) {
            return true;
        }
    }
    return false;
}

void* shim_symbol(const char* name) {
    const Shim* tables[] = {bionic_shims, android_shims, opensl_shims};
    for (size_t t = 0; t < COUNT(tables); t++) {
        for (const Shim* s = tables[t]; s->name; s++) {
            if (!strcmp(s->name, name)) {
                return s->address;
            }
        }
    }
    return NULL;
}
