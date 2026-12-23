// android-loader APP.apk [options]: see usage() and docs/ANDROID_PLAN.md
#include "loader.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern __thread void* bionic_slots[];

void say(const char* format, ...) {
    va_list args;
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
    fputc('\n', stderr);
}

void die(const char* format, ...) {
    va_list args;
    va_start(args, format);
    fputs("android-loader: ", stderr);
    vfprintf(stderr, format, args);
    va_end(args);
    fputc('\n', stderr);
    _exit(1);
}

static long memory(const char* field) {
    FILE* f = fopen("/proc/self/smaps_rollup", "r");
    char line[128];
    long value = 0;
    while (f && fgets(line, sizeof(line), f)) {
        if (!strncmp(line, field, strlen(field))) {
            value = atol(line + strlen(field));
        }
    }
    if (f) {
        fclose(f);
    }
    return value;
}

static void usage(void) {
    die("android-loader APP.apk [--data DIR] [--size WxH] [--two-screens | --second-every N] [--audit]\n"
        "  [--frames N] [--shot FRAME:FILE.bmp] [--tap FRAME:X,Y,LENGTH]...");
}

int main(int argc, char** argv) {
    const char* path = NULL;
    bool only_audit = false;
    options.data = ".";
    for (int i = 1; i < argc; i++) {
        const char* value = i + 1 < argc ? argv[i + 1] : "";
        int skip = 1;
        if (!strcmp(argv[i], "--data")) {
            options.data = value;
        } else if (!strcmp(argv[i], "--size") && sscanf(value, "%dx%d", &options.width, &options.height) == 2) {
        } else if (!strcmp(argv[i], "--frames")) {
            options.frames = atoi(value);
        } else if (!strcmp(argv[i], "--shot") && strchr(value, ':')) {
            options.shot_frame = atoi(value);
            options.shot = strchr(value, ':') + 1;
        } else if (!strcmp(argv[i], "--tap") && options.tap_count < (int)COUNT(options.taps)) {
            int n = options.tap_count++;
            if (sscanf(value, "%d:%d,%d,%d", &options.taps[n].frame, &options.taps[n].x, &options.taps[n].y,
                       &options.taps[n].length) != 4) {
                usage();
            }
        } else if (!strcmp(argv[i], "--two-screens")) {
            options.second = 1;
            skip = 0;
        } else if (!strcmp(argv[i], "--second-every") && atoi(value) > 0) {
            options.second = atoi(value); // refresh the lower copy only every so many frames
        } else if (!strcmp(argv[i], "--audit")) {
            audit = only_audit = true;
            skip = 0;
        } else if (argv[i][0] != '-' && !path) {
            path = argv[i];
            skip = 0;
        } else {
            usage();
        }
        i += skip;
    }
    if (!path) {
        usage();
    }
    char* thread;
    __asm__("mrs %0, tpidr_el0" : "=r"(thread));
    if ((char*)bionic_slots != thread + 16) {
        die("bionic's TLS slots are not where bionic code looks");
    }
    options.apk = apk_open(path);
    Module* libraries[32];
    int count = 0;
    const char* name;
    while (count < (int)COUNT(libraries) && (name = apk_find(options.apk, "lib/arm64-v8a/", ".so", count))) {
        size_t size;
        uint8_t* file = apk_read(options.apk, name, &size);
        libraries[count++] = module_load(strrchr(name, '/') + 1, file, size);
        free(file);
    }
    if (!count) {
        die("%s has no arm64-v8a library", path);
    }
    for (int i = 0; i < count; i++) {
        module_link(libraries[i]);
    }
    if (only_audit) {
        return 0;
    }
    if (!guest_symbol("Java_rgds_Probe_run")) {
        screen_open();
    }
    long before = memory("Pss:");
    // libc++ before what uses it
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < count; i++) {
            if ((module_symbol(libraries[i], "__cxa_throw") != NULL) == !pass) {
                module_start(libraries[i]);
            }
        }
    }
    void* found = guest_symbol("JNI_OnLoad");
    if (found) {
        ((int (*)(void*, void*))found)(jni_vm(), NULL);
    }
    int result = 0;
    if ((found = guest_symbol("ANativeActivity_onCreate"))) {
        run_native_activity(found);
    } else if ((found = guest_symbol("Java_rgds_Probe_run"))) {
        result = ((int (*)(void*, void*, void*))found)(jni_env(), jni_object("rgds/Probe"), asset_manager());
        _exit(result);
    } else if ((found = guest_symbol("Java_com_android_gles3jni_GLES3JNILib_init"))) {
        // a Java GLSurfaceView: a game's own profile names its entry points like these
        void* object = jni_object("com/android/gles3jni/GLES3JNILib");
        void (*resize)(void*, void*, int, int) = guest_symbol("Java_com_android_gles3jni_GLES3JNILib_resize");
        void (*step)(void*, void*) = guest_symbol("Java_com_android_gles3jni_GLES3JNILib_step");
        screen_context();
        ((void (*)(void*, void*))found)(jni_env(), object);
        resize(jni_env(), object, options.width, options.height);
        while (!screen_done()) {
            input_pump();
            step(jni_env(), object);
            screen_swap();
        }
    } else {
        die("no known way to start this app: it needs a profile");
    }
    sound_report();
    SAY("memory: %ld KiB PSS, %ld KiB before the app started", memory("Pss:"), before);
    _exit(result); // as Android does: the app's threads are still running
}
