// SPDX-License-Identifier: GPL-3.0-or-later
// One machine per Play process. Only load NEX programs, never launch Pi helpers.
#include "libretro.h"
#include "nextcore.h"
#include <string.h>

static retro_environment_t environment;
static retro_video_refresh_t video;
static retro_audio_sample_batch_t audio;
static retro_input_poll_t poll_input;
static retro_input_state_t input;
static char game[512], saves[512]; // nextcore's gameDir and saveDir limits
static unsigned keys[40];

// Left, right, down, up, fire. Index zero uses the Kempston port directly.
static const char* const mappings[] = {"", "67890", "12345", "58670", "opaqm"};
static unsigned mode;
static const struct retro_controller_description controllers[] = {
    {"Kempston Joystick", RETRO_DEVICE_JOYPAD},
    {"Sinclair 1 Joystick", RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD, 0)},
    {"Sinclair 2 Joystick", RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD, 1)},
    {"Cursor Joystick", RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD, 2)},
    {"QAOP Joystick", RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD, 3)},
};

void retro_set_environment(retro_environment_t cb) {
    environment = cb;
    static const struct retro_controller_info ports[] = {{controllers, sizeof controllers / sizeof *controllers},
                                                         {NULL, 0}};
    cb(RETRO_ENVIRONMENT_SET_CONTROLLER_INFO, (void*)ports);
}

void retro_set_video_refresh(retro_video_refresh_t cb) {
    video = cb;
}

void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) {
    audio = cb;
}

void retro_set_audio_sample(retro_audio_sample_t cb) {}

void retro_set_input_poll(retro_input_poll_t cb) {
    poll_input = cb;
}

void retro_set_input_state(retro_input_state_t cb) {
    input = cb;
}

void retro_set_controller_port_device(unsigned port, unsigned device) {
    if (port != 0) {
        return;
    }
    for (unsigned i = 0; i < sizeof controllers / sizeof *controllers; ++i) {
        if (controllers[i].id == device) {
            mode = i;
        }
    }
}

unsigned retro_api_version(void) {
    return RETRO_API_VERSION;
}

unsigned retro_get_region(void) {
    return RETRO_REGION_PAL;
}

void retro_get_system_info(struct retro_system_info* info) {
    *info = (struct retro_system_info){"nexplay", "fbdfdf1", "nex", true, false};
}

enum {
    FPS = 50,
    RATE = 44100,
    SAMPLES = RATE / FPS
};

void retro_get_system_av_info(struct retro_system_av_info* info) {
    *info = (struct retro_system_av_info){{NX_W, NX_H, NX_W2, NX_H, (float)NX_W / NX_H}, {FPS, RATE}};
}

void retro_init(void) {
    for (unsigned i = 0; i < 40; ++i) {
        const char* name = nx_key_name(i);
        keys[i] = !strcmp(name, "caps")     ? RETROK_LSHIFT
                  : !strcmp(name, "symbol") ? RETROK_LCTRL
                  : !strcmp(name, "enter")  ? RETROK_RETURN
                  : !strcmp(name, "space")  ? RETROK_SPACE
                                            : (unsigned)name[0];
    }
}

void retro_deinit(void) {}

bool retro_load_game(const struct retro_game_info* info) {
    enum retro_pixel_format format = RETRO_PIXEL_FORMAT_XRGB8888;
    const char* dir = NULL;
    if (!info || !info->path || strlen(info->path) >= sizeof game ||
        !environment(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format) ||
        !environment(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &dir) || !dir || !*dir || strlen(dir) >= sizeof saves) {
        return false;
    }
    strcpy(game, info->path);
    strcpy(saves, dir);
    return nx_load_file(game, saves) == 0;
}

void retro_reset(void) {
    nx_load_file(game, saves);
}

void retro_unload_game(void) {}

static bool button(unsigned id) {
    return input(0, RETRO_DEVICE_JOYPAD, 0, id) != 0;
}

void retro_run(void) {
    poll_input();
    const bool pad[] = {button(RETRO_DEVICE_ID_JOYPAD_LEFT), button(RETRO_DEVICE_ID_JOYPAD_RIGHT),
                        button(RETRO_DEVICE_ID_JOYPAD_DOWN), button(RETRO_DEVICE_ID_JOYPAD_UP),
                        button(RETRO_DEVICE_ID_JOYPAD_A)};
    // Merge touch and pad before updating the matrix so releasing one never drops the other.
    bool mapped[128] = {false};
    if (mode) {
        for (unsigned i = 0; i < 5; ++i) {
            mapped[(unsigned)mappings[mode][i]] = pad[i];
        }
        mapped[RETROK_SPACE] = button(RETRO_DEVICE_ID_JOYPAD_B);
    }
    for (unsigned i = 0; i < 40; ++i) {
        bool held = input(0, RETRO_DEVICE_KEYBOARD, 0, keys[i]) != 0;
        if (keys[i] == RETROK_RETURN) {
            held |= button(RETRO_DEVICE_ID_JOYPAD_START);
        }
        if (keys[i] == RETROK_SPACE) {
            held |= button(RETRO_DEVICE_ID_JOYPAD_X);
        }
        if (keys[i] == RETROK_1) {
            held |= button(RETRO_DEVICE_ID_JOYPAD_SELECT);
        }
        if (keys[i] == RETROK_m) {
            held |= button(RETRO_DEVICE_ID_JOYPAD_Y);
        }
        nx_key(i, held || (keys[i] < 128 && mapped[keys[i]]));
    }
    nx_joy(NX_JOY_LEFT, !mode && pad[0]);
    nx_joy(NX_JOY_RIGHT, !mode && pad[1]);
    nx_joy(NX_JOY_DOWN, !mode && pad[2]);
    nx_joy(NX_JOY_UP, !mode && pad[3]);
    nx_joy(NX_JOY_FIRE, !mode && pad[4]);
    nx_joy(0x20, !mode && button(RETRO_DEVICE_ID_JOYPAD_B));
    nx_frame();

    int width;
    const uint32_t* pixels = nx_render_wide(&width);
    static uint32_t rgb[NX_W2 * NX_H];
    for (int i = 0; i < width * NX_H; ++i) {
        uint32_t p = pixels[i]; // ABGR to XRGB
        rgb[i] = ((p & 255) << 16) | (p & 0xff00) | ((p >> 16) & 255);
    }
    video(rgb, width, NX_H, width * sizeof(*rgb));

    float mono[SAMPLES];
    int16_t stereo[SAMPLES * 2];
    nx_sound(mono, SAMPLES, RATE);
    for (int i = 0; i < SAMPLES; ++i) {
        float v = mono[i] * 0.7f;
        stereo[2 * i] = stereo[2 * i + 1] = (int16_t)((v < -1 ? -1 : v > 1 ? 1 : v) * 32767);
    }
    audio(stereo, SAMPLES);
}

size_t retro_serialize_size(void) {
    return 0;
}

bool retro_serialize(void* data, size_t size) {
    return false;
}

bool retro_unserialize(const void* data, size_t size) {
    return false;
}

void* retro_get_memory_data(unsigned id) {
    return NULL;
}

size_t retro_get_memory_size(unsigned id) {
    return 0;
}

void retro_cheat_reset(void) {}

void retro_cheat_set(unsigned index, bool enabled, const char* code) {}

bool retro_load_game_special(unsigned type, const struct retro_game_info* info, size_t count) {
    return false;
}
