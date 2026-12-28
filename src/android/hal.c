// hal.c: Android's sound driver (audio.primary.redroid.so, 32-bit as the service that loads it). redroid's own
// (audio.primary.default.so) takes sound and drops it; this one stands before it and changes only the output's timing and
// writing: the sound goes to /ipc/sound.sock, where sound.c plays it. Nobody there (a closed game): dropped at the same
// pace. Built by tools/android_container/hal.sh, without Android's headers: the few layouts used are below, checked
// against the stub's code (Android 12's hardware.h and audio.h).
//
// After the connection both ways are plain: S16LE stereo at 48 kHz out; back, for each piece played, two int32: frames
// taken, and frames still ahead of the last one in the speaker's buffer.
#include <stddef.h>
#include <stdint.h>

typedef int (*call)(void);
struct device;
struct output;
struct module;

struct timespec32 {
    long sec, nsec;
};

struct device { // hw_device_t, then audio_hw_device's calls
    uint32_t tag, version;
    void* module;
    uint32_t reserved[12];
    int (*close)(struct device*);
    call supported, init_check, voice_volume, set_volume, get_volume, mode, set_mic, get_mic, set_parameters,
        get_parameters, input_size;
    int (*open_output)(struct device*, int, uint32_t, uint32_t, void*, struct output**, const char*);
    void (*close_output)(struct device*, struct output*);
};

struct output { // audio_stream_out
    call rate, set_rate, size, channels, format, set_format;
    int (*standby)(struct output*);
    call dump, get_device, set_device, get_parameters, set_parameters, add_effect, remove_effect;
    uint32_t (*latency)(const struct output*);
    call set_volume;
    long (*write)(struct output*, const void*, size_t);
    int (*render_position)(const struct output*, uint32_t*);
    call next_timestamp, set_callback, pause, resume, drain, flush;
    int (*position)(const struct output*, uint64_t*, struct timespec32*);
};

struct methods {
    int (*open)(const struct module*, const char*, struct device**);
};

struct module { // hw_module_t
    uint32_t tag;
    uint16_t api, hal_api;
    const char *id, *name, *author;
    const struct methods* methods;
    void* handle;
    uint32_t reserved[25];
};

void* dlopen(const char*, int);
void* dlsym(void*, const char*);
int socket(int, int, int), connect(int, const void*, unsigned), close(int), usleep(unsigned);
int setsockopt(int, int, int, const void*, unsigned), clock_gettime(int, struct timespec32*);
long send(int, const void*, size_t, int), recv(int, void*, size_t, int);
int pthread_mutex_lock(void*), pthread_mutex_unlock(void*);

enum {
    RATE = 48000,
    AHEAD = 480,   // frames sent and not yet taken by the player
    NO_WAIT = 0x40 // MSG_DONTWAIT
};

static struct {
    int lock; // bionic's pthread_mutex_t, 4 bytes, zero when new
    int fd, last_delay;
    uint32_t waiting;         // sent, not yet taken
    uint64_t written, before; // all of it, and what of it was before the last standby
    int64_t tried, told, paced;
} out = {.fd = -1};

static int (*open_stub_output)(struct device*, int, uint32_t, uint32_t, void*, struct output**, const char*);

static int64_t micros(void) {
    struct timespec32 t;
    clock_gettime(1, &t);
    return (int64_t)t.sec * 1000000 + (uint32_t)t.nsec / 1000u;
}

static void lose(void) {
    if (out.fd >= 0) {
        close(out.fd);
    }
    out.fd = -1, out.waiting = 0, out.last_delay = 0;
}

static void reach(void) {
    const int64_t t = micros();
    if (out.fd >= 0 || t - out.tried < 300000) {
        return;
    }
    out.tried = t;

    static const struct {
        uint16_t family;
        char path[108];
    } address = {1, "/ipc/sound.sock"};

    const int fd = socket(1, 1 | 02000000, 0);
    if (fd < 0) {
        return;
    }
    const long patience[2] = {0, 500000}; // a stopped player must not hold Android's sound service
    setsockopt(fd, 1, 20, patience, sizeof(patience));
    setsockopt(fd, 1, 21, patience, sizeof(patience));
    if (connect(fd, &address, sizeof(address))) {
        close(fd);
        return;
    }
    out.fd = fd, out.waiting = 0, out.last_delay = 0;
}

static int taken(int flags) { // one answer; 0 when there is none
    int32_t answer[2];
    size_t got = 0;
    while (got < sizeof(answer)) {
        const long n = recv(out.fd, (char*)answer + got, sizeof(answer) - got, got ? 0 : flags);
        if (n <= 0) {
            if (n == 0 || !flags) {
                lose();
            }
            return 0;
        }
        got += n;
    }
    out.waiting -= (uint32_t)answer[0] < out.waiting ? (uint32_t)answer[0] : out.waiting;
    out.last_delay = answer[1], out.told = micros();
    return 1;
}

static long write_out(struct output* s, const void* sound, size_t bytes) {
    (void)s;
    const uint32_t frames = bytes / 4;
    pthread_mutex_lock(&out.lock);
    reach();
    for (size_t sent = 0; out.fd >= 0 && sent < bytes;) {
        const long n = send(out.fd, (const char*)sound + sent, bytes - sent, 0x4000);
        if (n <= 0) {
            lose();
            break;
        }
        sent += n;
    }
    out.written += frames;
    if (out.fd >= 0) {
        out.waiting += frames, out.paced = 0;
        while (out.fd >= 0 && taken(NO_WAIT)) {}
        while (out.fd >= 0 && out.waiting > AHEAD) { // the player's pace is the speaker's
            pthread_mutex_unlock(&out.lock);
            pthread_mutex_lock(&out.lock);
            taken(0);
        }
        pthread_mutex_unlock(&out.lock);
        return bytes;
    }
    const int64_t t = micros(), length = frames * 125 / 6; // a frame's 1000000 / 48000
    if (out.paced < t - 100000) {
        out.paced = t;
    }
    out.paced += length;
    const int64_t wait = out.paced - t;
    pthread_mutex_unlock(&out.lock);
    if (wait > 0) {
        usleep((unsigned)wait);
    }
    return bytes;
}

static uint64_t heard(int64_t now) {
    int64_t ahead = out.waiting + out.last_delay;
    if (out.fd >= 0) {
        ahead -= (int32_t)(now - out.told) * 6 / 125; // it has played on since it said so
    }
    ahead = ahead < 0 ? 0 : ahead;
    return out.written > (uint64_t)ahead ? out.written - ahead : 0;
}

static int position(const struct output* s, uint64_t* frames, struct timespec32* when) {
    (void)s;
    pthread_mutex_lock(&out.lock);
    clock_gettime(1, when);
    *frames = heard((int64_t)when->sec * 1000000 + (uint32_t)when->nsec / 1000u);
    pthread_mutex_unlock(&out.lock);
    return 0;
}

static int render_position(const struct output* s, uint32_t* frames) {
    uint64_t all;
    struct timespec32 when;
    position(s, &all, &when);
    *frames = all > out.before ? (uint32_t)(all - out.before) : 0;
    return 0;
}

static uint32_t latency(const struct output* s) {
    (void)s;
    return 45; // what the player keeps ahead, and one piece on its way
}

static int standby(struct output* s) {
    (void)s;
    pthread_mutex_lock(&out.lock);
    lose(); // the player lets go of the speaker when the last of it has sounded
    out.tried = 0, out.before = out.written, out.paced = 0;
    pthread_mutex_unlock(&out.lock);
    return 0;
}

static int open_output(struct device* d, int handle, uint32_t devices, uint32_t flags, void* config,
                       struct output** stream, const char* address) {
    const int failed = open_stub_output(d, handle, devices, flags, config, stream, address);
    if (!failed) {
        struct output* s = *stream;
        s->write = write_out, s->standby = standby, s->latency = latency;
        s->position = position, s->render_position = render_position;
    }
    return failed;
}

static int open_device(const struct module* m, const char* name, struct device** device) {
    (void)m;
    void* stub = dlopen("/vendor/lib/hw/audio.primary.default.so", 2);
    const struct module* real = stub ? dlsym(stub, "HMI") : NULL;
    if (!real) {
        return -19;
    }
    const int failed = real->methods->open(real, name, device);
    if (!failed) {
        open_stub_output = (*device)->open_output, (*device)->open_output = open_output;
    }
    return failed;
}

static const struct methods methods = {open_device};

__attribute__((visibility("default"))) struct module HMI = {.tag = 0x48574d54, // HWMT
                                                            .api = 1,
                                                            .hal_api = 0x100,
                                                            .id = "audio",
                                                            .name = "RG DS sound",
                                                            .author = "RG DS Core",
                                                            .methods = &methods};

_Static_assert(sizeof(struct module) == 128 && offsetof(struct device, close) == 60 &&
                   offsetof(struct device, open_output) == 108 && offsetof(struct output, write) == 64 &&
                   offsetof(struct output, position) == 96,
               "Android's layout");
