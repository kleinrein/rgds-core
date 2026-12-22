// rgds_prof.so: a sampling profiler that rides along with a process (LD_PRELOAD), for a handheld with no perf.
//
//   RGDS_PROF=/path/out LD_PRELOAD=/path/rgds_prof.so program ...
//
// Every millisecond of CPU time the process uses (ITIMER_PROF), the thread that was running records its thread id,
// program counter and return address (x30: the caller of a leaf function). At exit, or on SIGUSR2, it writes
// out.samples (milliseconds since start, tid, pc and lr in hex) and out.maps (a copy of /proc/self/maps) and out.threads (tid name); turning
// addresses into function names happens on a machine with the unstripped libraries (rgds_prof_report.py).
// RGDS_PROF_START=N skips the first N seconds (boot), RGDS_PROF_HZ sets the rate (default 1000).
// RGDS_PROF_STACKS=HEX also writes out.stacks: for the ioctl with that request code, who called it (ms, tid, then the
// return addresses up the frame-pointer chain), for the first 60,000 calls after the start.
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <stdarg.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#define MAX_SAMPLES (4u << 20)

struct sample {
    uint32_t tid, ms;
    uint64_t pc, lr;
#ifdef RGDS_EVENT_PHASE
    unsigned phase;
#endif
#ifdef RGDS_PROF_ARM_EE
    // ARMSX2 30f990c113 on the Plus only, with a readable EE JIT cache.
    uint32_t instruction, previous;
    uint32_t dispatch_pc, at_dispatch;
    uint64_t next_event, last_event;
#endif
};

static struct sample* samples;
#ifdef RGDS_EVENT_PHASE
_Alignas(64) unsigned rgds_event_phase;
_Static_assert(__atomic_always_lock_free(sizeof(unsigned), 0), "signal-safe phase reads required");
#endif
#ifdef RGDS_PROF_ARM_EE
static _Atomic uintptr_t ee_schedule;
void rgds_prof_ee_schedule(uintptr_t address) {
    atomic_store_explicit(&ee_schedule, address, memory_order_release);
}
#endif
static atomic_uint used;
static char out[512];
static atomic_int written;
static double start_after;
static struct timespec began;

// Every ioctl counted by request code, with the time it took (out.ioctls: request hex, calls, total ms; after the start only), so kernel
// time in a GPU driver can be split into submits, waits, buffer creation and so on.
#define IOCTL_SLOTS 128

static struct {
    _Atomic unsigned long request;
    atomic_ulong calls, ns;
} ioctls[IOCTL_SLOTS];

#define STACK_DEPTH 14
#define MAX_STACKS 60000u

static struct stack {
    uint32_t tid, ms;
    uint64_t pc[STACK_DEPTH];
}* stacks;

static atomic_uint stacks_used;
static unsigned long stack_request;

static double elapsed(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec - began.tv_sec + (now.tv_nsec - began.tv_nsec) / 1e9;
}

// AArch64 keeps x29 chains by default (GCC and Clang): each frame record is {caller's x29, return address}.
__attribute__((noinline)) static void record_stack(double seconds) {
    unsigned at = atomic_fetch_add_explicit(&stacks_used, 1, memory_order_relaxed);
    if (at >= MAX_STACKS) {
        return;
    }
    struct stack* s = &stacks[at];
    s->tid = (uint32_t)syscall(SYS_gettid);
    s->ms = (uint32_t)(seconds * 1000);
    uintptr_t* frame = __builtin_frame_address(0);
    const uintptr_t low = (uintptr_t)frame;
    for (int depth = 0; depth < STACK_DEPTH; ++depth) {
        s->pc[depth] = frame[1];
        uintptr_t next = frame[0];
        if (next <= (uintptr_t)frame || next - low > (8u << 20) || (next & 15)) {
            break;
        }
        frame = (uintptr_t*)next;
    }
}

int ioctl(int fd, unsigned long request, ...) {
    static int (*real)(int, unsigned long, ...);
    if (!real) {
        real = (int (*)(int, unsigned long, ...))dlsym(RTLD_NEXT, "ioctl");
    }
    va_list args;
    va_start(args, request);
    void* arg = va_arg(args, void*);
    va_end(args);
    if (!samples) {
        return real(fd, request, arg);
    }
    const double seconds = elapsed();
    if (seconds < start_after) {
        return real(fd, request, arg);
    }
    if (stacks && request == stack_request) {
        record_stack(seconds);
    }
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    int result = real(fd, request, arg);
    clock_gettime(CLOCK_MONOTONIC, &b);
    unsigned long slot = (request * 2654435761u) % IOCTL_SLOTS;
    for (int i = 0; i < IOCTL_SLOTS; ++i, slot = (slot + 1) % IOCTL_SLOTS) {
        unsigned long expected = 0;
        if (atomic_load(&ioctls[slot].request) == request ||
            atomic_compare_exchange_strong(&ioctls[slot].request, &expected, request)) {
            atomic_fetch_add(&ioctls[slot].calls, 1);
            atomic_fetch_add(&ioctls[slot].ns,
                             (unsigned long)((b.tv_sec - a.tv_sec) * 1000000000L + b.tv_nsec - a.tv_nsec));
            break;
        }
    }
    return result;
}

static void on_prof(int sig, siginfo_t* info, void* context) {
    (void)sig;
    (void)info;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    const double seconds = now.tv_sec - began.tv_sec + (now.tv_nsec - began.tv_nsec) / 1e9;
    if (seconds < start_after) {
        return;
    }
    unsigned at = atomic_fetch_add_explicit(&used, 1, memory_order_relaxed);
    if (at >= MAX_SAMPLES) {
        return;
    }
    const ucontext_t* uc = context;
    samples[at].tid = (uint32_t)syscall(SYS_gettid);
    samples[at].ms = (uint32_t)(seconds * 1000);
    samples[at].pc = uc->uc_mcontext.pc;
    samples[at].lr = uc->uc_mcontext.regs[30];
#ifdef RGDS_EVENT_PHASE
    samples[at].phase = __atomic_load_n(&rgds_event_phase, __ATOMIC_RELAXED);
#endif
#ifdef RGDS_PROF_ARM_EE
    // Capture before the JIT can recycle this block. Stay on this page.
    uintptr_t pc = uc->uc_mcontext.pc;
    if (pc >= 0x111d00000ULL && pc < 0x117d00000ULL && !(pc & 3)) {
        const volatile uint32_t *code = (const volatile uint32_t *)pc;
        samples[at].instruction = code[0];
        // At DispatcherReg's final BR, w0 still holds the full guest PC.
        // Only sample this exact pinned layout, before the branch executes.
        if (pc == 0x111d000b8ULL && code[0] == 0xd61f0220 &&
            code[-1] == 0xf9400231 && code[-2] == 0x8b000631 &&
            code[-3] == 0xf8617a31 && code[-7] == 0x53107c01 &&
            code[-8] == 0xb942aa80) {
            samples[at].at_dispatch = 1;
            samples[at].dispatch_pc = (uint32_t)uc->uc_mcontext.regs[0];
        }
        if (pc & 4095) samples[at].previous = code[-1];
        // The EE thread is interrupted within generated code, outside
        // the event handler. The adapter checks the build and mapping.
        uintptr_t schedule = atomic_load_explicit(&ee_schedule, memory_order_acquire);
        if (schedule) {
            const volatile uint64_t *cycles = (const volatile uint64_t *)schedule;
            samples[at].next_event = cycles[0];
            samples[at].last_event = cycles[1];
        }
    }
#endif
}

static void copy_file(const char* from, const char* to) {
    FILE *in = fopen(from, "r"), *o = fopen(to, "w");
    char buffer[4096];
    size_t n;
    while (in && o && (n = fread(buffer, 1, sizeof buffer, in)) > 0) {
        fwrite(buffer, 1, n, o);
    }
    if (in) {
        fclose(in);
    }
    if (o) {
        fclose(o);
    }
}

static void dump(void) {
    if (!samples || atomic_exchange(&written, 1)) {
        return;
    }
    struct itimerval off = {0};
    setitimer(ITIMER_PROF, &off, NULL);
    char path[600];
    // Match relative sample times to CLOCK_MONOTONIC frame markers.
    snprintf(path, sizeof path, "%s.origin", out);
    FILE* origin = fopen(path, "w");
    if (origin) {
        fprintf(origin, "%lld.%09ld\n", (long long)began.tv_sec, began.tv_nsec);
        fclose(origin);
    }
    snprintf(path, sizeof path, "%s.maps", out);
    copy_file("/proc/self/maps", path);
    snprintf(path, sizeof path, "%s.threads", out);
    FILE* f = fopen(path, "w");
    DIR* tasks = opendir("/proc/self/task");
    for (struct dirent* e; f && tasks && (e = readdir(tasks));) {
        if (e->d_name[0] == '.') {
            continue;
        }
        char comm_path[300], comm[64] = "";
        snprintf(comm_path, sizeof comm_path, "/proc/self/task/%s/comm", e->d_name);
        FILE* c = fopen(comm_path, "r");
        if (c) {
            if (fgets(comm, sizeof comm, c)) {
                comm[strcspn(comm, "\n")] = 0;
            }
            fclose(c);
        }
        fprintf(f, "%s %s\n", e->d_name, comm);
    }
    if (tasks) {
        closedir(tasks);
    }
    if (f) {
        fclose(f);
    }
    snprintf(path, sizeof path, "%s.ioctls", out);
    f = fopen(path, "w");
    for (int i = 0; f && i < IOCTL_SLOTS; ++i) {
        if (ioctls[i].request) {
            fprintf(f, "%lx %lu %.1f\n", (unsigned long)ioctls[i].request, (unsigned long)ioctls[i].calls,
                    ioctls[i].ns / 1e6);
        }
    }
    if (f) {
        fclose(f);
    }
    unsigned kept = atomic_load(&stacks_used);
    if (kept > MAX_STACKS) {
        kept = MAX_STACKS;
    }
    if (stacks) {
        snprintf(path, sizeof path, "%s.stacks", out);
        f = fopen(path, "w");
        for (unsigned i = 0; f && i < kept; ++i) {
            fprintf(f, "%u %u", stacks[i].ms, stacks[i].tid);
            for (int d = 0; d < STACK_DEPTH && stacks[i].pc[d]; ++d) {
                fprintf(f, " %llx", (unsigned long long)stacks[i].pc[d]);
            }
            fputc('\n', f);
        }
        if (f) {
            fclose(f);
        }
    }
    snprintf(path, sizeof path, "%s.samples", out);
    f = fopen(path, "w");
    unsigned n = atomic_load(&used);
    if (n > MAX_SAMPLES) {
        n = MAX_SAMPLES;
    }
    for (unsigned i = 0; f && i < n; ++i) {
        fprintf(f, "%u %u %llx %llx\n", samples[i].ms, samples[i].tid, (unsigned long long)samples[i].pc,
                (unsigned long long)samples[i].lr);
    }
    if (f) {
        fclose(f);
    }
    fprintf(stderr, "rgds_prof: %u samples to %s\n", n, path);
#ifdef RGDS_EVENT_PHASE
    snprintf(path, sizeof path, "%s.phases", out);
    f = fopen(path, "w");
    if (f) {
        for (unsigned i = 0; i < n; ++i)
            fprintf(f, "%u %u %u\n", samples[i].ms, samples[i].tid, samples[i].phase);
        fclose(f);
    }
#endif
#ifdef RGDS_PROF_ARM_EE
    snprintf(path, sizeof path, "%s.ee", out);
    f = fopen(path, "w");
    for (unsigned i = 0; f && i < n; ++i) {
        const struct sample *s = samples + i;
        if (s->instruction)
            fprintf(f, "%u %u %llx %08x %08x\n", s->ms, s->tid, (unsigned long long)s->pc,
                    s->previous, s->instruction);
    }
    if (f) fclose(f);
    if (atomic_load_explicit(&ee_schedule, memory_order_relaxed)) {
        snprintf(path, sizeof path, "%s.dispatch", out);
        f = fopen(path, "w");
        for (unsigned i = 0; f && i < n; ++i) {
            const struct sample *s = samples + i;
            if (s->at_dispatch)
                fprintf(f, "%u %u %08x\n", s->ms, s->tid, s->dispatch_pc);
        }
        if (f) fclose(f);
        snprintf(path, sizeof path, "%s.events", out);
        f = fopen(path, "w");
        for (unsigned i = 0; f && i < n; ++i) {
            const struct sample *s = samples + i;
            if (s->instruction && s->last_event)
                fprintf(f, "%u %u %llu %llu\n", s->ms, s->tid,
                        (unsigned long long)s->last_event, (unsigned long long)s->next_event);
        }
        if (f) fclose(f);
    }
#endif
}

static void on_usr2(int sig) {
    (void)sig;
    dump();
}

__attribute__((constructor)) static void start(void) {
    const char* target = getenv("RGDS_PROF");
    if (!target || !*target) {
        return;
    }
    snprintf(out, sizeof out, "%s", target);
    unsetenv("LD_PRELOAD"); // not into the children (the runtime's helpers)
    samples = calloc(MAX_SAMPLES, sizeof *samples);
    if (!samples) {
        return;
    }
    const char* after = getenv("RGDS_PROF_START");
    start_after = after ? atof(after) : 0;
    clock_gettime(CLOCK_MONOTONIC, &began);
    const char* wanted = getenv("RGDS_PROF_STACKS");
    if (wanted && *wanted) {
        stack_request = strtoul(wanted, NULL, 16);
        stacks = calloc(MAX_STACKS, sizeof *stacks);
    }
    const char* hz_env = getenv("RGDS_PROF_HZ");
    int hz = hz_env ? atoi(hz_env) : 1000;
    if (hz < 1) {
        hz = 1000;
    }
    struct sigaction prof = {0};
    prof.sa_sigaction = on_prof;
    prof.sa_flags = SA_SIGINFO | SA_RESTART;
    sigaction(SIGPROF, &prof, NULL);
    signal(SIGUSR2, on_usr2);
    atexit(dump);
    struct itimerval every = {{0, 1000000 / hz}, {0, 1000000 / hz}};
    setitimer(ITIMER_PROF, &every, NULL);
}

__attribute__((destructor)) static void stop(void) {
    dump();
}
