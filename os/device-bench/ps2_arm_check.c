// Load only a trusted ARMSX2 build. No graphics, firmware or game required.
#include "libretro.h"
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

static bool has_gl;

static bool environment(unsigned cmd, void *data)
{
    if (cmd == RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION) {
        *(unsigned *)data = 2;
        return true;
    }
    if (cmd == RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2) {
        const struct retro_core_options_v2 *options = data;
        for (const struct retro_core_option_v2_definition *d = options->definitions; d->key; d++) {
            if (strcmp(d->key, "armsx2_renderer")) continue;
            for (size_t i = 0; i < RETRO_NUM_CORE_OPTION_VALUES_MAX && d->values[i].value; i++)
                if (!strcmp(d->values[i].value, "OpenGL")) has_gl = true;
        }
        return true;
    }
    return false;
}

#define RESOLVE(name) \
    __typeof__(&name) fn_##name = dlsym(handle, #name); \
    if (!fn_##name) { fprintf(stderr, "%s\n", dlerror()); return 1; }

int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    void *handle = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!handle) { fprintf(stderr, "%s\n", dlerror()); return 1; }
    RESOLVE(retro_api_version)
    RESOLVE(retro_get_system_info)
    RESOLVE(retro_get_system_av_info)
    RESOLVE(retro_set_environment)
    RESOLVE(retro_run)
    RESOLVE(retro_load_game)
    RESOLVE(retro_unserialize)
    RESOLVE(retro_serialize)
    if (fn_retro_api_version() != RETRO_API_VERSION) return 1;
    struct retro_system_info info = {0};
    struct retro_system_av_info av = {0};
    fn_retro_get_system_info(&info);
    fn_retro_set_environment(environment);
    fn_retro_get_system_av_info(&av);
    if (!info.library_name || !info.library_version || !info.valid_extensions) return 1;
    printf("%s %s, %s, %ux%u, %.0f Hz, GL=%d\n", info.library_name,
        info.library_version, info.valid_extensions, av.geometry.max_width,
        av.geometry.max_height, av.timing.sample_rate, has_gl);
    return strcmp(info.library_name, "ARMSX2") || strcmp(info.library_version, argv[2])
        || !strstr(info.valid_extensions, "|iso|") || !info.need_fullpath
        || !has_gl || av.timing.sample_rate != 48000 || !av.geometry.max_width
        || !av.geometry.max_height;
}
