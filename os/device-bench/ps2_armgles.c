// Linux ARM64 adapter for ARMSX2 30f990c113: core.so of the PS2 engine (src/runtime/ps2_engine.hpp) and the bench.
// Link to armsx2_libretro.so and use SDL_NO_SIGNAL_HANDLERS=1 before SDL_Init.
// The renderer detects the client API at runtime. Only request ES on this core.
#include "libretro.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
static retro_environment_t host;
static retro_hw_context_reset_t destroy_context;
static bool destroy_pending;

// rgds-play calls context_destroy immediately before retro_unload_game
// with GL current. Let the VM stop its graphics thread before releasing
// the shared EGL context. This assumes the bench never hot-swaps contexts.
static void defer_destroy(void) {
    destroy_pending = true;
}

void retro_unload_game(void) {
    void (*unload)(void) = dlsym(RTLD_NEXT, "retro_unload_game");
    unload();
    if (destroy_pending && destroy_context) {
        destroy_pending = false;
        destroy_context();
    }
}

static void native_size(struct retro_system_av_info* av) {
    if(av->geometry.base_width <= 720 && av->geometry.base_height <= 576) {
        av->geometry.max_width = 720;
        av->geometry.max_height = 576;
    }
}
static bool env(unsigned cmd, void* data) {
    if (cmd == RETRO_ENVIRONMENT_GET_VARIABLE && data) {
        struct retro_variable *var = data;
        const char *scale = getenv("RGDS_ARM_TEST_SCALE");
        // The libretro option parses integer values only. Leave the private
        // INI value intact for explicitly requested GPU diagnostics.
        if (var->key && !strcmp(var->key, "armsx2_upscale") && scale &&
            (!strcmp(scale, "0.5") || !strcmp(scale, "0.75"))) {
            var->value = NULL;
            fprintf(stderr, "ARMSX2 adapter: using INI scale %s\n", scale);
            return false;
        }
    }
    if(cmd == RETRO_ENVIRONMENT_SET_HW_RENDER && data) {
        struct retro_hw_render_callback* hw = data;
        if(hw->context_type == RETRO_HW_CONTEXT_OPENGL_CORE || hw->context_type == RETRO_HW_CONTEXT_OPENGL) {
            fprintf(stderr,"ARMSX2 adapter: GL %u.%u -> GLES 3.1\n",hw->version_major,hw->version_minor);
            hw->context_type = RETRO_HW_CONTEXT_OPENGLES_VERSION;
            hw->version_major = 3;
            hw->version_minor = 1;
            destroy_context = hw->context_destroy;
            hw->context_destroy = defer_destroy;
        }
    }
    if(cmd == RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO && data) {
        struct retro_system_av_info copy = *(struct retro_system_av_info*)data;
        native_size(&copy);
        return host(cmd,&copy);
    }
    return host(cmd,data);
}
void retro_set_environment(retro_environment_t cb) {
    void (*orig)(retro_environment_t) = dlsym(RTLD_NEXT,"retro_set_environment");
    host = cb;
    orig(env);
}
void retro_get_system_av_info(struct retro_system_av_info* av) {
    void (*orig)(struct retro_system_av_info*) = dlsym(RTLD_NEXT,"retro_get_system_av_info");
    orig(av);
    native_size(av);
}
