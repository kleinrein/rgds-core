// Runs an Android app's own arm64-v8a libraries on Linux (docs/ANDROID_PLAN.md). Proof of concept, not in the image.
#pragma once
#include <link.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define COUNT(a) (sizeof(a) / sizeof(*(a)))
#define SAY(...) say(__VA_ARGS__)
void say(const char* format, ...) __attribute__((format(printf, 1, 2)));
void die(const char* format, ...) __attribute__((noreturn, format(printf, 1, 2)));

// apk.c
typedef struct Apk Apk;
Apk* apk_open(const char* path);
void* apk_read(Apk*, const char* name, size_t* size); // NULL when absent; a NUL follows the data
const char* apk_find(Apk*, const char* prefix, const char* suffix, int index);

// elf.c
typedef struct Module Module;
Module* module_load(const char* name, const uint8_t* file, size_t size);
void module_link(Module*);  // relocations: load every library first
void module_start(Module*); // constructors
void* module_symbol(Module*, const char* name);
void* guest_symbol(const char* name);
int guest_iterate(int (*callback)(struct dl_phdr_info*, size_t, void*), void* data);
// A function that names itself when called: fatal, or logged once and answered with 0
void* make_stub(const char* name, bool fatal);
extern bool audit;

// The shim tables, by exported name
typedef struct {
    const char* name;
    void* address;
} Shim;

extern const Shim bionic_shims[], android_shims[], opensl_shims[];
void* shim_symbol(const char* name);
void* resolve(const char* name); // shims, then the app's libraries, then the host
bool abi_differs(const char* name);

// android.c
extern struct Options {
    Apk* apk;
    const char *data, *shot;
    int width, height, frames, shot_frame, second;

    struct {
        int frame, x, y, length;
    } taps[64];

    int tap_count;
} options;

void screen_open(void);
void screen_context(void); // for apps whose Java side owns the surface
void screen_swap(void);
bool screen_done(void);
void input_pump(void);
void run_native_activity(void* on_create);
void* asset_manager(void);

// jni.c
void* jni_env(void);
void* jni_vm(void);
void* jni_object(const char* class_name);

// opensl.c
void sound_report(void);
