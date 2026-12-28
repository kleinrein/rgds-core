// tone.c: a 440 Hz tone at half strength inside Android, through AAudio as games play it: tone SECONDS. Says what it got,
// and how far behind the speaker is. Built by tone.sh, run with inside.py as `linker64 /data/local/tmp/tone 5`.
#include <stdint.h>
void *dlopen(const char*, int), *dlsym(void*, const char*);
int printf(const char*, ...), atoi(const char*), clock_gettime(int, long*);
void __libc_init(void*, void (*)(void), int (*)(int, char**), void* const*);

static int run(int seconds) {
    void* lib = dlopen("libaaudio.so", 2);
#define F(ret, name, ...) ret (*name)(__VA_ARGS__) = dlsym(lib, "AAudio" #name)
    F(int, _createStreamBuilder, void**);
    F(void, StreamBuilder_setSampleRate, void*, int);
    F(void, StreamBuilder_setChannelCount, void*, int);
    F(void, StreamBuilder_setFormat, void*, int);
    F(void, StreamBuilder_setPerformanceMode, void*, int);
    F(int, StreamBuilder_openStream, void*, void**);
    F(int, Stream_requestStart, void*);
    F(int, Stream_write, void*, const void*, int, int64_t);
    F(int, Stream_getXRunCount, void*);
    F(int, Stream_getBufferSizeInFrames, void*);
    F(int, Stream_getSampleRate, void*);
    F(int64_t, Stream_getFramesWritten, void*);
    F(int, Stream_getTimestamp, void*, int, int64_t*, int64_t*);
    F(int, Stream_close, void*);
    printf("library %p\n", lib);
    void *builder, *stream;
    int e = _createStreamBuilder(&builder);
    StreamBuilder_setSampleRate(builder, 48000), StreamBuilder_setChannelCount(builder, 2);
    StreamBuilder_setFormat(builder, 1), StreamBuilder_setPerformanceMode(builder, 12);
    if (e || (e = StreamBuilder_openStream(builder, &stream)) || (e = Stream_requestStart(stream))) {
        printf("aaudio %d\n", e);
        return 1;
    }
    printf("rate %d buffer %d\n", Stream_getSampleRate(stream), Stream_getBufferSizeInFrames(stream));
    // a sine by rotation: cos and sin of 2 pi 440 / 48000
    double x = 16384, y = 0;
    const double c = .99834183, s = .05756403;
    static int16_t piece[960] = {1}; // Android's loader crashes on a program whose writable part is all zero
    for (int i = 0; i < seconds * 100; ++i) {
        for (int k = 0; k < 480; ++k) {
            const double nx = x * c - y * s, ny = x * s + y * c;
            x = nx, y = ny;
            piece[k * 2] = piece[k * 2 + 1] = (int16_t)y;
        }
        if ((e = Stream_write(stream, piece, 480, 1000000000)) != 480) {
            printf("wrote %d\n", e);
        }
        if (i % 100 == 99) {
            int64_t frame = 0, when = 0;
            long t[2];
            e = Stream_getTimestamp(stream, 1, &frame, &when);
            clock_gettime(1, t);
            const int64_t heard = frame + (t[0] * 1000000000ll + t[1] - when) * 48 / 1000000;
            printf("%d s: gaps %d, delay %d ms (%d)\n", (i + 1) / 100, Stream_getXRunCount(stream),
                   (int)((Stream_getFramesWritten(stream) - heard) / 48), e);
        }
    }
    Stream_close(stream);
    return 0;
}

static int entry(int count, char** words) {
    return run(count > 1 ? atoi(words[1]) : 3);
}

__attribute__((used)) void begin(void* stack) {
    static void* const none[3];
    __libc_init(stack, 0, entry, none);
}

__asm__(".globl _start\n_start: mov x29, #0\nmov x30, #0\nmov x0, sp\nb begin\n");
