// Optional benchmark extension for ps2_armgles.c and ARMSX2 30f990c113.
// Use only with a private, trusted state from the same build and disc.
#define _GNU_SOURCE
#include "libretro.h"
#include <link.h>
#include <dirent.h>
#include <dlfcn.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static retro_audio_sample_batch_t output;
static uint64_t samples;
static retro_video_refresh_t video;
static unsigned int pictures;
static void (*step)(unsigned long, unsigned int);

// Read-only snapshots of IopThread::g_thread in the pinned Linux nightly.
// Reject other builds, including source rebuilds with a different layout.
static uintptr_t iop_thread;
static int find_iop(struct dl_phdr_info *info, size_t size, void *context) {
    (void)size;
    const uintptr_t base = info->dlpi_addr;
    if (base + 0x200eff0 != (uintptr_t)context) return 0;
    static const unsigned char note[] = {
        4,0,0,0,8,0,0,0,3,0,0,0,'G','N','U',0,
        0xd2,0x55,0x5e,0x51,0xe1,0x17,0x63,0x27
    };
    bool pinned = false, mapped = false;
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr) *p = &info->dlpi_phdr[i];
        if (p->p_type == PT_NOTE && p->p_vaddr == 0x2a8 && p->p_filesz == sizeof note)
            pinned = !memcmp((const void *)(base + p->p_vaddr), note, sizeof note);
        if (p->p_type == PT_LOAD && (p->p_flags & PF_R) && p->p_vaddr <= 0x2462100 &&
            p->p_vaddr + p->p_memsz >= 0x44aaec0) mapped = true;
    }
    if (pinned && mapped) {
        iop_thread = base + 0x2462100;
        void (*schedule)(uintptr_t) = dlsym(RTLD_DEFAULT, "rgds_prof_ee_schedule");
        if (schedule) schedule(base + 0x44aaeb0);
    }
    return 1;
}

static unsigned long long counter(unsigned offset) {
    return __atomic_load_n((const uint64_t *)(iop_thread + offset), __ATOMIC_RELAXED);
}

static void count_video(const void *data, unsigned width, unsigned height, size_t pitch) {
    if (data) ++pictures;
    video(data, width, height, pitch);
}

void retro_set_video_refresh(retro_video_refresh_t cb) {
    void (*set_video)(retro_video_refresh_t) = dlsym(RTLD_NEXT, "retro_set_video_refresh");
    step = dlsym(RTLD_DEFAULT, "rgds_arm_step");
    video = cb;
    set_video(step && cb ? count_video : cb);
}

// Count accepted stereo frames, including silence. Count no audio data twice
// if the frontend accepts only a partial batch. The device output stays muted.
static size_t count_audio(const int16_t *data, size_t frames) {
    size_t accepted = output(data, frames);
    samples += accepted;
    // RGDS_ARM_AUDIO: keep the accepted sound as raw 48 kHz stereo s16.
    static FILE *dump;
    static bool opened;
    if (!opened) {
        const char *path = getenv("RGDS_ARM_AUDIO");
        opened = true;
        if (path) dump = fopen(path, "wb");
    }
    if (dump) fwrite(data, 4, accepted, dump);
    return accepted;
}

void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) {
    void (*set_audio)(retro_audio_sample_batch_t) =
        dlsym(RTLD_NEXT, "retro_set_audio_sample_batch");
    output = cb;
    set_audio(count_audio);
}

static bool checkpoint(const char *path, bool saving) {
    size_t (*get_size)(void) = dlsym(RTLD_NEXT, "retro_serialize_size");
    bool (*save)(void *, size_t) = dlsym(RTLD_NEXT, "retro_serialize");
    bool (*load)(const void *, size_t) = dlsym(RTLD_NEXT, "retro_unserialize");
    if (!get_size || !save || !load) return false;
    const size_t cap = get_size();
    if (cap < 9 || cap > 68u * 1024 * 1024) return false;
    // This core stores a native u64 length followed by a compressed archive.
    // Leave the unused pages of the fixed-size allocation untouched.
    unsigned char *buf = calloc(1, cap);
    if (!buf) return false;
    uint64_t n = 0;
    bool ok = false;
    if (saving) {
        if (save(buf, cap)) {
            memcpy(&n, buf, sizeof n);
            if (n && n <= cap - sizeof n) {
                FILE *f = fopen(path, "wbx");
                if (f) {
                    ok = fwrite(buf, 1, n + sizeof n, f) == n + sizeof n;
                    if (fclose(f)) ok = false;
                    if (!ok) remove(path);
                }
            }
        }
    } else {
        FILE *f = fopen(path, "rb");
        if (f) {
            if (fread(&n, sizeof n, 1, f) && n && n <= cap - sizeof n &&
                fread(buf + sizeof n, 1, n, f) == n && fgetc(f) == EOF && !ferror(f)) {
                memcpy(buf, &n, sizeof n);
                ok = load(buf, cap);
            }
            fclose(f);
        }
    }
    free(buf);
    return ok;
}

// Snapshot the four workers around gameplay. The optional affinity experiment
// affects this replay only, after the checkpoint load. Never expand a cpuset.
static void sample_schedule(unsigned long frame, const char *id, const char *name, bool loaded) {
    const bool ee = !strcmp(name, "CPU Thread");
    const bool worker = ee || !strcmp(name, "IOP") || !strcmp(name, "MTVU") || !strcmp(name, "GS");
    const char *pin = getenv("RGDS_ARM_PIN_EE");
    const bool separate = pin && !strcmp(pin, "separate");
    if (!worker && !(loaded && separate)) return;
    const pid_t tid = (pid_t)strtol(id, NULL, 10);
    cpu_set_t mask;
    if (tid <= 0 || sched_getaffinity(tid, sizeof mask, &mask)) return;
    if (loaded && (separate || (ee && pin && !strcmp(pin, "1"))) && CPU_ISSET(3, &mask)) {
        if (ee) {
            CPU_ZERO(&mask);
            CPU_SET(3, &mask);
        } else {
            if (CPU_COUNT(&mask) == 1) return;
            CPU_CLR(3, &mask);
        }
        if (sched_setaffinity(tid, sizeof mask, &mask) ||
            sched_getaffinity(tid, sizeof mask, &mask)) {
            perror("worker affinity");
            return;
        }
    }
    if (!worker) return;
    unsigned bits = 0;
    for (int i = 0; i < 4; ++i)
        if (CPU_ISSET(i, &mask)) bits |= 1u << i;
    char path[320], line[256];
    snprintf(path, sizeof path, "/proc/self/task/%s/sched", id);
    FILE *f = fopen(path, "r");
    if (!f) return;
    long migrations = -1, preemptions = -1;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "se.nr_migrations : %ld", &migrations) == 1) continue;
        if (sscanf(line, "nr_involuntary_switches : %ld", &preemptions) == 1) break;
    }
    fclose(f);
    if (migrations >= 0 && preemptions >= 0)
        fprintf(stderr, "armsched %lu %s %u %ld %ld %s\n", frame, id, bits,
                migrations, preemptions, name);
}

// The Plus kernel exposes per-thread utime/stime even without schedstat.
// Read once per marker so startup and checkpoint work stay out of the deltas.
static void sample_threads(unsigned long frame, bool loaded) {
    DIR *tasks = opendir("/proc/self/task");
    if (!tasks) return;
    struct dirent *entry;
    while ((entry = readdir(tasks))) {
        if (entry->d_name[0] == '.') continue;
        char path[320], line[1024];
        snprintf(path, sizeof path, "/proc/self/task/%s/stat", entry->d_name);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        if (fgets(line, sizeof line, f)) {
            char *start = strchr(line, '('), *end = strrchr(line, ')');
            if (start && end && end > start) {
                *end = 0;
                sample_schedule(frame, entry->d_name, start + 1, loaded);
                // Fields 3 through 13 precede the two CPU tick counters.
                unsigned long long user, kernel;
                if (sscanf(end + 1, "%*s %*s %*s %*s %*s %*s %*s %*s %*s %*s %*s %llu %llu",
                           &user, &kernel) == 2)
                    fprintf(stderr, "armcpu %lu %s %llu %s\n", frame, entry->d_name,
                            user + kernel, start + 1);
            }
        }
        fclose(f);
    }
    closedir(tasks);
}

void rgds_pace_start(void); // ps2_pace.c
void rgds_pace(void);

void retro_run(void) {
    static void (*run)(void);
    static unsigned long frame, at;
    static const char *path;
    static bool saving;
    static bool thread_stats;
    if (!run) {
        run = dlsym(RTLD_NEXT, "retro_run");
        const char *iop = getenv("RGDS_ARM_IOP_STATS");
        if (iop && !strcmp(iop, "1")) {
            dl_iterate_phdr(find_iop, (void *)run);
            if (!iop_thread) fprintf(stderr, "armiop unavailable for this build\n");
        }
        const char *stats = getenv("RGDS_ARM_THREAD_STATS");
        thread_stats = stats && !strcmp(stats, "1");
        if (thread_stats) fprintf(stderr, "armhz %ld\n", sysconf(_SC_CLK_TCK));
        const char *when = getenv("RGDS_ARM_STATE_AT");
        at = when ? strtoul(when, NULL, 10) : 0;
        path = getenv("RGDS_ARM_SAVE");
        saving = path != NULL;
        if (!path) path = getenv("RGDS_ARM_LOAD");
    }
    rgds_pace_start();
    run();
    rgds_pace();
    ++frame;
    if (step) {
        step(frame, pictures);
        pictures = 0;
    }
    bool loaded = false;
    if (path && frame == at) {
        bool ok = checkpoint(path, saving);
        loaded = ok && !saving;
        fprintf(stderr, "armstate %s %lu %s\n", saving ? "save" : "load", frame,
                ok ? "ok" : "failed");
    }
    // RGDS_ARM_THEN_SAVE at RGDS_ARM_THEN_AT: a new checkpoint further on, to play a route in steps.
    static unsigned long then_at;
    if (frame == 1 && getenv("RGDS_ARM_THEN_SAVE") && getenv("RGDS_ARM_THEN_AT"))
        then_at = strtoul(getenv("RGDS_ARM_THEN_AT"), NULL, 10);
    if (then_at && frame == then_at)
        fprintf(stderr, "armstate then %lu %s\n", frame, checkpoint(getenv("RGDS_ARM_THEN_SAVE"), true) ? "ok" : "failed");
    if (frame % 60 == 0 || frame == at) {
        struct timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        fprintf(stderr, "armtime %lu %lld.%09ld %llu\n", frame, (long long)t.tv_sec,
                t.tv_nsec, (unsigned long long)samples);
        if (thread_stats) sample_threads(frame, loaded);
        // Slices, idle ns, EE event tests, lag ns, hold ns, near-bound ns.
        if (iop_thread) {
            fprintf(stderr, "armiop %lu %llu %llu %llu %llu %llu %llu\n", frame,
                    counter(0x32008), counter(0x32050), counter(0x31fa0),
                    counter(0x31ef8), counter(0x31f18), counter(0x31f98));
            // Event tests entered via wait-loop, timeout or interpreter skips.
            fprintf(stderr, "armff %lu %llu %llu %llu\n", frame,
                    counter(0x31fa8), counter(0x31fb0), counter(0x31fb8));
        }
    }
}
