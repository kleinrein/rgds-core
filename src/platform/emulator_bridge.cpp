#define SDL_MAIN_HANDLED
#include <SDL.h>
#include "touch.hpp"
#include "ds_companion.hpp"
#include "manual_reading.hpp"
#include "frame_rate.hpp"
#include "dsperate_state.hpp"
#include <dlfcn.h>
#include <dirent.h>
#include <sys/resource.h>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <exception>
#include <string>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <sys/wait.h>
#include <cerrno>
#include <vector>
#include <algorithm>
#include <array>
#include <sstream>
#include <tuple>
#include "platform/emulator_overlay.hpp"
#include "platform/game_shader.hpp"
#include "platform/game_input.hpp"
#include "platform/control_mapping.hpp"
#include "platform/mainline_controls.hpp"
#include "platform/wayland_role.hpp"
#include "platform/alsa_mixer.hpp"
#include "platform/haptics.hpp"
#include <sys/file.h>
#include <fcntl.h>
#ifdef __linux__
#include <linux/input.h>
#include <sys/ioctl.h>
#include <sys/sysmacros.h>
#include <cstdarg>
#endif
#include <atomic>
#include <mutex>
#include <thread>

extern char** environ;

namespace fs = std::filesystem;
void shader_result(bool applied);

namespace {
std::map<SDL_Window*, std::string> panel_roles;

bool independent_wayland() {
    const char* mode = std::getenv("RGDS_SESSION_PLATFORM");
    const char* video = std::getenv("SDL_VIDEODRIVER");
    return mode && std::strcmp(mode, "independent") == 0 && video && std::strcmp(video, "wayland") == 0;
}

using Stamp = std::array<long long, 5>; // mtime, ctime, size, inode, device
std::string core, control, autostate, state_dir, state_slot, token, last_token;
bool initialized = false, autosave = true, saving = false, quitting = false, failed = false, autoload = false;
bool atomic_state_replace = false, play_state_replace = false;
unsigned long long opened = 0, save_at = 0, pulse_at = 0, candidate_at = 0, quit_at = 0;
// A save on the way home waits this long after its "Saving" card goes up, so the card is on the panels before the
// engine's main thread is busy writing (0: none waiting).
unsigned long long save_inject_at = 0;
constexpr unsigned long long busy_card_ms = 150;
int pulse = 0;
std::map<std::string, Stamp> before;
std::string candidate;
Stamp candidate_stamp{};
std::deque<SDL_Event> events;
std::deque<SDL_Event> releases;
unsigned long long release_at = 0;
bool shared_menu = false, loading = false;
// Read by the present hooks, which DSCore runs on its present thread.
std::atomic<bool> enhanced_game_texture{false};
// Either compositor can produce 640x480 game textures independently.
bool scaled_3d = false, scaled_2d = false;
std::atomic<int> live_shader{0};
// DSCore's HD 2D (rgds_2d=4): the GPU reconstruction runs in the screen draw, under the live shader or alone.
std::atomic<bool> hd_live{false};
// Bridge state changes happen on the thread that polls SDL events. A present
// on another thread reads the atomics above and posts a shader outcome here.
std::atomic<std::thread::id> event_thread{};
std::atomic<int> shader_outcome{0}; // 1 applied, 2 unavailable, from another thread
std::atomic<bool> blocked_shared{false};

bool on_event_thread() {
    auto id = event_thread.load(std::memory_order_relaxed);
    return id == std::thread::id{} || id == std::this_thread::get_id();
}

int previous_shader = 0;
std::atomic<bool> shader_waiting{false};
// The engine presents through rgds_present_canvas (DSCore's direct present):
// no SDL renderer draw carries the frame, so no GL filter pass can replace
// it. A filter chosen now is saved and takes effect on the next launch,
// which the launcher plans with the renderer sink.
std::atomic<bool> direct_present{false};

// DSCore's own screen filters on its direct present (dscore/src/frontend/sdl/screen_filter.cpp): true when the engine
// took filter `id` (0, Off, included) and draws it from the next frame; false where it cannot, or is not DSCore.
bool engine_screen_filter(int id) {
    static auto set = reinterpret_cast<int (*)(int)>(dlsym(RTLD_DEFAULT, "rgds_set_screen_filter"));
    return set && set(id) == 1;
}

// DS reading mode (manual_reading.hpp): opened, closed and touched on the event thread; the present threads only
// read manual_shown and paint the lower panel.
rgds::ManualReading manual_reading;
std::atomic<bool> manual_shown{false};
// A DS game's companion (ds_companion.hpp), in the same place and the same way; never both. While neither is open, its
// button may stand in the corner of the touch screen.
rgds::DsCompanion ds_companion;
std::atomic<bool> companion_shown{false}, companion_corner_shown{false};
bool companion_known = false, companion_supported = false, companion_corner_down = false;

bool lower_panel_taken() {
    return manual_shown || companion_shown;
}

unsigned long long shader_requested_at = 0;
rgds::EmulatorOverlay overlay_renderer;
rgds::FrameCounterRate game_rate;
rgds::FrameStats frame_stats;
std::atomic<bool> stats_resumed{false};
std::mutex stats_mutex;
void* stats_source = nullptr;
std::string stats_path;
rgds::GameShader game_shader;
rgds::ControlMapping control_mapping;
rgds::ControlShortcut control_shortcut;
std::string controls_global, controls_local;
unsigned long long controls_poll_at = 0;
std::array<long long, 8> controls_stamp{};
std::deque<std::pair<SDL_Event, unsigned long long>> delayed_start_events;
std::map<SDL_JoystickID, std::array<bool, 16>> event_sources;
std::map<SDL_JoystickID, Uint8> event_hats;
std::map<std::pair<SDL_JoystickID, int>, bool> event_thresholds;
std::map<std::tuple<Uint32, SDL_JoystickID, int>, SDL_Event> delivered_controls;
// DSCore's sticks as buttons (Controls' stick rows): where each pad's sticks are, and which directions are down.
std::map<SDL_JoystickID, std::array<int, 4>> stick_axes;
std::map<SDL_JoystickID, std::array<bool, 8>> stick_held;
void release_controls();
void graphics_texture_changed(bool enhanced);
void write_cheats(bool force = false);
void write_net();
void release_touch_after_resume();
bool open_manual();
bool open_companion();
void close_companion();
void close_manual();

void remember_control_event(const SDL_Event& event) {
    Uint32 kind = event.type;
    SDL_JoystickID device = 0;
    int code = 0;
    bool down = false;
    if (kind == SDL_JOYBUTTONDOWN || kind == SDL_JOYBUTTONUP) {
        if (event.jbutton.button >= 16 && event.jbutton.button <= 18) {
            return;
        }
        device = event.jbutton.which;
        code = event.jbutton.button;
        down = kind == SDL_JOYBUTTONDOWN;
        kind = SDL_JOYBUTTONDOWN;
    } else if (kind == SDL_CONTROLLERBUTTONDOWN || kind == SDL_CONTROLLERBUTTONUP) {
        device = event.cbutton.which;
        code = event.cbutton.button;
        down = kind == SDL_CONTROLLERBUTTONDOWN;
        kind = SDL_CONTROLLERBUTTONDOWN;
    } else if (kind == SDL_JOYHATMOTION) {
        device = event.jhat.which;
        code = event.jhat.hat;
        down = event.jhat.value != 0;
    } else if (kind == SDL_CONTROLLERAXISMOTION) {
        device = event.caxis.which;
        code = event.caxis.axis;
        down = event.caxis.value != 0;
    } else {
        return;
    }
    auto key = std::make_tuple(kind, device, code);
    if (down) {
        delivered_controls[key] = event;
    } else {
        delivered_controls.erase(key);
    }
}

void release_controls() {
    for (auto& held : delivered_controls) {
        auto event = held.second;
        if (event.type == SDL_JOYBUTTONDOWN) {
            event.type = SDL_JOYBUTTONUP;
            event.jbutton.state = SDL_RELEASED;
        } else if (event.type == SDL_CONTROLLERBUTTONDOWN) {
            event.type = SDL_CONTROLLERBUTTONUP;
            event.cbutton.state = SDL_RELEASED;
        } else if (event.type == SDL_JOYHATMOTION) {
            event.jhat.value = SDL_HAT_CENTERED;
        } else if (event.type == SDL_CONTROLLERAXISMOTION) {
            event.caxis.value = 0;
        }
        events.push_back(event);
    }
    delivered_controls.clear();
    event_sources.clear();
    event_hats.clear();
    event_thresholds.clear();
    stick_axes.clear();
    stick_held.clear();
    delayed_start_events.clear();
}

thread_local bool presenting_renderer = false;
thread_local bool drawing_shader = false;
thread_local bool reading_native_event = false, reading_native_buttons = false;

struct NativeInputGuard {
    bool& value;
    bool before;

    explicit NativeInputGuard(bool& field) : value(field), before(field) { value = true; }

    ~NativeInputGuard() { value = before; }
};

bool fast_forward = false;
unsigned long long ds_lid_reopen = 0, ds_mic_release = 0;
std::string speed_token;
unsigned long long load_at = 0;
unsigned long long command_poll_at = 0, stamp_poll_at = 0, block_poll_at = 0;
bool blocked_cache = false;
unsigned long long volume_poll_at = 0;
int watched_volume = -1;
std::string volume_token;
std::string volume_data, block_path;
// Game rumble (rgds_rumble): the strength the launcher passed (RGDS_RUMBLE,
// 0 off), read again from ui.ini each time the game comes back from the
// in-game menu, where it can be changed. -1 until first read.
std::atomic<int> rumble_strength{-1};
int saved_rumble_strength();

struct FileIdentity {
    dev_t device{};
    ino_t inode{};
    off_t size{};
    timespec modified{}, changed{};

    bool operator==(const FileIdentity& other) const {
        return device == other.device && inode == other.inode && size == other.size &&
               modified.tv_sec == other.modified.tv_sec && modified.tv_nsec == other.modified.tv_nsec &&
               changed.tv_sec == other.changed.tv_sec && changed.tv_nsec == other.changed.tv_nsec;
    }
};

struct SmallFile {
    std::string path, value;
    FileIdentity identity{};
    bool present = false, known = false;

    bool refresh() {
        struct stat info{};
        RGDS_PROFILE(file_stats, 1);
        if (stat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode)) {
            bool changed = present;
            present = false;
            known = true;
            value.clear();
            return changed;
        }
#ifdef __APPLE__
        FileIdentity next{info.st_dev, info.st_ino, info.st_size, info.st_mtimespec, info.st_ctimespec};
#else
        FileIdentity next{info.st_dev, info.st_ino, info.st_size, info.st_mtim, info.st_ctim};
#endif
        if (known && present && next == identity) {
            return false;
        }
        // Session commands/status are atomically replaced; only changed files
        // need parsing. Failed reads remain retryable at the next poll.
        if (info.st_size < 0 || info.st_size > 4096) {
            return false;
        }
        std::ifstream stream(path);
        std::array<char, 4096> buffer{};
        RGDS_PROFILE(file_reads, 1);
        stream.read(buffer.data(), buffer.size());
        if (stream.bad() || (!stream.eof() && stream.fail())) {
            return false;
        }
        value.assign(buffer.data(), size_t(stream.gcount()));
        identity = next;
        present = known = true;
        return true;
    }
};

SmallFile command_file, volume_file, hud_file, resume_file, speed_request;
double resume_monotonic = 0, resume_realtime = 0;

struct NativeTexture {
    SDL_Renderer* renderer = nullptr;
    bool game = false;
    int applied = -1;
    int grid_w = 0, grid_h = 0; // RG DS Play's named game picture: shaded as a screen of its own size
};

std::map<SDL_Texture*, NativeTexture> native_textures;
std::set<SDL_Texture*> play_screens; // named by rgds_play_screen
std::mutex textures_mutex;           // native_textures and renderer_contexts

void graphics_texture_changed(bool enhanced) {
    std::lock_guard<std::mutex> guard(textures_mutex);
    enhanced_game_texture = enhanced;
    native_textures.clear();
}

std::map<SDL_Renderer*, SDL_GLContext> renderer_contexts;

void forget_native_renderer(SDL_Renderer* renderer) {
    std::lock_guard<std::mutex> guard(textures_mutex);
    for (auto item = native_textures.begin(); item != native_textures.end();) {
        if (item->second.renderer == renderer) {
            item = native_textures.erase(item);
        } else {
            ++item;
        }
    }
}

void update_resume() {
    if (!resume_file.refresh()) {
        return;
    }
    resume_monotonic = resume_realtime = 0;
    std::istringstream fields(resume_file.value);
    std::string line;
    while (std::getline(fields, line)) {
        if (line.rfind("monotonic=", 0) == 0) {
            resume_monotonic = std::atof(line.c_str() + 10);
        } else if (line.rfind("realtime=", 0) == 0) {
            resume_realtime = std::atof(line.c_str() + 9);
        }
    }
    if (resume_monotonic > 0 || resume_realtime > 0) {
        // SIGSTOP may precede the next gate poll, so no blocked edge was seen.
        // Rebase on the presenting thread: a stopped process cannot sample pause.
        stats_resumed = true;
        release_controls();
        release_touch_after_resume();
        if (!volume_data.empty()) {
            rumble_strength = saved_rumble_strength();
        }
        control_shortcut.menu_pending = control_shortcut.tap = control_shortcut.start_seen = false;
        control_shortcut.latched = control_shortcut.start || control_shortcut.menu;
    }
}

// runtime/audio.py `sync` without a Python process (~0.5 s each, two or three
// per engine start and one per menu resume): reapply the saved level to the
// DAC under the runtime's volume lock. No saved level yet: the helper decides.
bool sync_saved_volume(const char* data) {
#ifdef __linux__
    int lock = open((std::string(data) + "/session/volume.lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lock < 0) {
        return false;
    }
    while (flock(lock, LOCK_EX) < 0 && errno == EINTR) {}
    int level = -1;
    bool schema = false;
    std::ifstream file(std::string(data) + "/volume.ini");
    std::string line;
    while (std::getline(file, line)) {
        if (line == "schema=1") {
            schema = true;
        } else if (line.rfind("volume=", 0) == 0) {
            char* end = nullptr;
            long value = std::strtol(line.c_str() + 7, &end, 10);
            if (end && !*end && value >= 0 && value <= 100) {
                level = int(value);
            }
        }
    }
    bool ok = schema && level >= 0 && rgds::write_saved_level(level);
    flock(lock, LOCK_UN);
    close(lock);
    return ok;
#else
    (void)data;
    return false;
#endif
}

bool sync_volume() {
    const char *helper = std::getenv("RGDS_VOLUME_HELPER"), *data = std::getenv("RGDS_VOLUME_DATA");
    if (!helper || !data) {
        return true;
    }
    static thread_local bool active = false;
    if (active) {
        return true;
    }
    if (sync_saved_volume(data)) {
        return true;
    }
    active = true;
    std::vector<char*> environment;
    for (char** item = environ; *item; item++) {
        if (std::strncmp(*item, "LD_PRELOAD=", 11) != 0 && std::strncmp(*item, "LD_LIBRARY_PATH=", 16) != 0) {
            environment.push_back(*item);
        }
    }
    environment.push_back(nullptr);
    // rgds-run beside the helper's release (<app>/runtime/audio.py -> <app>/bin/rgds-run) does the same without an
    // interpreter (docs/ARCHITECTURE.md#game-runner); a release without it keeps the Python helper.
    std::string native = helper;
    const auto slash = native.rfind('/');
    native = slash == std::string::npos ? std::string() : native.substr(0, slash);
    const auto parent = native.rfind('/');
    native = parent == std::string::npos ? std::string() : native.substr(0, parent) + "/bin/rgds-run";
    const bool use_native = !native.empty() && access(native.c_str(), X_OK) == 0;
    pid_t child = fork();
    int status = 1;
    if (child == 0) {
        if (use_native) {
            char* native_arguments[] = {const_cast<char*>(native.c_str()), const_cast<char*>("audio"),
                                        const_cast<char*>("sync"),         const_cast<char*>("--data"),
                                        const_cast<char*>(data),           nullptr};
            execve(native.c_str(), native_arguments, environment.data());
        }
        char* arguments[] = {const_cast<char*>("python3"),
                             const_cast<char*>("-B"),
                             const_cast<char*>(helper),
                             const_cast<char*>("sync"),
                             const_cast<char*>("--data"),
                             const_cast<char*>(data),
                             nullptr};
        execve("/usr/bin/python3", arguments, environment.data());
        _exit(127);
    }
    if (child > 0) {
        int result = 0;
        pid_t waited;
        do {
            waited = waitpid(child, &result, 0);
        } while (waited < 0 && errno == EINTR);
        if (waited == child && WIFEXITED(result)) {
            status = WEXITSTATUS(result);
        }
    }
    active = false;
    if (status != 0) {
        std::fprintf(stderr, "RGDS: audio held muted; volume synchronization failed\n");
        std::fflush(stderr);
    }
    return status == 0;
}
#ifdef RGDS_BRIDGE_TESTS
unsigned long long test_time = 1;
unsigned long long test_clock_step = 0;

unsigned long long now() {
    test_time += test_clock_step;
    return test_time;
}
#else
unsigned long long now() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return static_cast<unsigned long long>(t.tv_sec) * 1000 + t.tv_nsec / 1000000;
}
#endif
std::string env(const char* name) {
    const char* value = std::getenv(name);
    return value ? value : "";
}

extern "C" int SDL_Init(Uint32 flags) {
    using Fn = int (*)(Uint32);
    static auto next = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "SDL_Init"));
    int result = next ? next(flags) : -1;
    if (result == 0 && (flags & SDL_INIT_VIDEO) &&
        (env("RGDS_SESSION_PLATFORM") == "independent" || env("RGDS_DEVICE_MODEL") == "rg-ds-plus") &&
        env("RGDS_CORE") == "dsperate") {
        auto count = rgds::overlay_sdl<decltype(&SDL_GetNumVideoDisplays)>("SDL_GetNumVideoDisplays");
        auto name = rgds::overlay_sdl<decltype(&SDL_GetDisplayName)>("SDL_GetDisplayName");
        int top = -1, bottom = -1;
        if (count && name) {
            for (int i = 0; i < count(); i++) {
                const char* label = name(i);
                if (!label) {
                    continue;
                }
                if (env("RGDS_TOP_DISPLAY") == label || env("RGDS_TOP_DISPLAY") == std::to_string(i)) {
                    top = i;
                }
                if (env("RGDS_BOTTOM_DISPLAY") == label || env("RGDS_BOTTOM_DISPLAY") == std::to_string(i)) {
                    bottom = i;
                }
            }
        }
        if (top >= 0 && bottom >= 0 && top != bottom) {
            std::string mapping = "upper=" + std::to_string(top) + ",lower=" + std::to_string(bottom);
            setenv("DS_DUAL_SCREENS", mapping.c_str(), 1);
        }
    }
    return result;
}

// ROCKNIX's joypad driver on RG DS OS (BananaLinux's kernel) reports mainline BTN_* codes with the F key as
// BTN_MODE (MainlineControls::from_joypad). The stock firmware's driver has the same name but its own numbering, so
// only the independent session reads it as mainline.
bool rocknix_joypad(const char* label) {
    return label && std::strcmp(label, "retrogame_joypad") == 0 && env("RGDS_SESSION_PLATFORM") == "independent";
}

extern "C" SDL_bool SDL_IsGameController(int index) {
    using Fn = SDL_bool (*)(int);
    static auto next = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "SDL_IsGameController"));
    if (env("RGDS_SESSION_PLATFORM") == "independent" || env("RGDS_DEVICE_MODEL") == "rg-ds-plus") {
        auto name = rgds::overlay_sdl<decltype(&SDL_JoystickNameForIndex)>("SDL_JoystickNameForIndex");
        auto guid = rgds::overlay_sdl<decltype(&SDL_JoystickGetDeviceGUID)>("SDL_JoystickGetDeviceGUID");
        auto text = rgds::overlay_sdl<decltype(&SDL_JoystickGetGUIDString)>("SDL_JoystickGetGUIDString");
        auto add = rgds::overlay_sdl<decltype(&SDL_GameControllerAddMapping)>("SDL_GameControllerAddMapping");
        const char* label = name ? name(index) : nullptr;
        if (label && guid && text && add &&
            (std::strstr(label, "retrogame_joypad") || std::strstr(label, "ANBERNIC-rk3568") ||
             std::strcmp(label, "gpio-keys-control") == 0)) {
            static std::map<std::string, bool> configured;
            char identifier[33]{};
            text(guid(index), identifier, sizeof(identifier));
            if (!configured[identifier]) {
                std::string faces = "a:b0,b:b1,x:b3,y:b2";
                std::string mapping =
                    std::string(identifier) + ",RGDS console," + faces +
                    ",back:b6,guide:b8,start:b7,leftstick:b9,rightstick:b12,leftshoulder:b4,rightshoulder:b5,dpup:h0.1,dpleft:h0.8,dpdown:h0.4,dpright:h0.2,leftx:a0,lefty:a1,rightx:a2,righty:a3,lefttrigger:b10,righttrigger:b11,platform:Linux,";
                if (std::strcmp(label, "gpio-keys-control") == 0) {
                    faces = "a:b1,b:b0,x:b2,y:b3";
                    mapping =
                        std::string(identifier) + ",RGDS mainline," + faces +
                        ",back:b8,guide:b16,start:b9,leftstick:b10,rightstick:b11,leftshoulder:b4,rightshoulder:b5,dpup:b12,dpdown:b13,dpleft:b14,dpright:b15,lefttrigger:b6,righttrigger:b7,platform:Linux,";
                } else if (rocknix_joypad(label)) {
                    // The joypad reports both sticks (ABS_X/Y, ABS_RX/RY as a0-a3); without them SDL sends DSCore
                    // no stick motion, so neither the pen nor the Controls stick rows move anything.
                    faces = "a:b1,b:b0,x:b2,y:b3";
                    mapping =
                        std::string(identifier) + ",RGDS mainline joypad," + faces +
                        ",back:b8,guide:b10,start:b9,leftstick:b11,rightstick:b12,leftshoulder:b4,rightshoulder:b5,dpup:b13,dpdown:b14,dpleft:b15,dpright:b16,leftx:a0,lefty:a1,rightx:a2,righty:a3,lefttrigger:b6,righttrigger:b7,platform:Linux,";
                }
                configured[identifier] = add(mapping.c_str()) >= 0;
            }
        }
    }
    return next ? next(index) : SDL_FALSE;
}

// Input reads go to the selected SDL library under the shared menu, otherwise to the next SDL.
// Menu/volume clients are owned by RGDS and never enter another UI controller.
void* input_symbol(const char* name) {
    if (shared_menu) {
        static void* vendor = []() {
            auto path = std::getenv("RGDS_SDL_LIBRARY");
            return path ? dlopen(path, RTLD_NOW | RTLD_LOCAL) : nullptr;
        }();
        if (vendor) {
            if (auto symbol = dlsym(vendor, name)) {
                return symbol;
            }
        }
    }
    return dlsym(RTLD_NEXT, name);
}

const char* joystick_label(SDL_Joystick* stick) {
    static auto name = reinterpret_cast<const char* (*)(SDL_Joystick*)>(dlsym(RTLD_NEXT, "SDL_JoystickName"));
    return name ? name(stick) : nullptr;
}

bool joypad_joystick(SDL_Joystick* stick) {
    return rocknix_joypad(joystick_label(stick));
}

bool mainline_joystick(SDL_Joystick* stick) {
    const char* label = joystick_label(stick);
    return label && (std::strcmp(label, "gpio-keys-control") == 0 || rocknix_joypad(label));
}

// MainlineControls numbers buttons as gpio-keys does; the joypad's own index for one of them.
int mainline_index(SDL_Joystick* stick, int raw) {
    return raw >= 0 && joypad_joystick(stick) ? rgds::MainlineControls::to_joypad(raw) : raw;
}

rgds::MainlineControls mainline_controls;

bool normalize_joystick_event(SDL_Event& event) {
    if (event.type == SDL_JOYDEVICEREMOVED) {
        mainline_controls.directions.erase(event.jdevice.which);
        mainline_controls.joypads.erase(event.jdevice.which);
        return true;
    }
    if (event.type != SDL_JOYBUTTONDOWN && event.type != SDL_JOYBUTTONUP) {
        return true;
    }
    static auto from_id =
        reinterpret_cast<SDL_Joystick* (*)(SDL_JoystickID)>(dlsym(RTLD_NEXT, "SDL_JoystickFromInstanceID"));
    auto stick = from_id ? from_id(event.jbutton.which) : nullptr;
    if (stick && joypad_joystick(stick)) {
        mainline_controls.joypads.insert(event.jbutton.which);
    }
    return !stick || !mainline_joystick(stick) || mainline_controls.normalize(event);
}

int saved_rumble_strength() {
    int strength = std::clamp(std::atoi(env("RGDS_RUMBLE").c_str()), 0, 100);
    // ui.ini is the player's and volume.ini the handheld's: one folder only for the owner.
    const auto own_ui = env("RGDS_UI_FILE");
    std::ifstream ui(own_ui.empty() ? volume_data + "/ui.ini" : own_ui);
    bool on = strength > 0;
    for (std::string line; std::getline(ui, line);) {
        if (line == "game_rumble=0" || line == "game_rumble=1") {
            on = line.back() == '1';
        } else if (line.rfind("rumble_strength=", 0) == 0) {
            strength = std::clamp(std::atoi(line.c_str() + 16), 10, 100);
        }
    }
    return on ? strength : 0;
}

// A screenshot's buzz, at the player's menu haptics strength (ui.ini, as the launcher's own patterns).
void shutter_buzz() {
    static rgds::Haptics motor;
    static int strength = -1;
    if (strength < 0) {
        const auto own_ui = env("RGDS_UI_FILE");
        std::ifstream ui(own_ui.empty() ? volume_data + "/ui.ini" : own_ui);
        bool on = true;
        strength = 60;
        for (std::string line; std::getline(ui, line);) {
            if (line == "menu_haptics=0" || line == "menu_haptics=1") {
                on = line.back() == '1';
            } else if (line.rfind("haptic_strength=", 0) == 0) {
                strength = std::clamp(std::atoi(line.c_str() + 16), 0, 100);
            }
        }
        if (!on) {
            strength = 0;
        }
    }
    motor.set_strength(strength);
    motor.play(rgds::Haptic::Save);
}

// RGDS_GAME_TRIGGERS: the triggers the game's system uses as its own buttons (the Dreamcast's L2 and R2). A
// fast-forward or checkpoint button among them stays the game's; the menu helper acts on Menu + that button.
void load_controls() {
    control_mapping.load(controls_global, controls_local);
    auto triggers = "," + env("RGDS_GAME_TRIGGERS") + ",";
    for (int which = 0; which < control_mapping.action_count; which++) {
        int& source = control_mapping.action_button(which);
        if ((source == 12 && triggers.find(",l2,") != std::string::npos) ||
            (source == 13 && triggers.find(",r2,") != std::string::npos)) {
            source = rgds::control_none;
        }
    }
}

void initialize() {
    if (initialized) {
        return;
    }
    initialized = true;
    overlay_renderer.on_shutter = shutter_buzz;
    core = env("RGDS_CORE");
    control = env("RGDS_CONTROL_FILE");
    autostate = env("RGDS_AUTOSTATE_FILE");
    state_dir = env("RGDS_STATE_DIR");
    state_slot = env("RGDS_STATE_SLOT");
    autosave = env("RGDS_AUTOSAVE") != "0";
    autoload = env("RGDS_AUTOLOAD") == "1";
    shared_menu = env("RGDS_SHARED_MENU") == "1";
    scaled_3d = env("RGDS_OWN_FF_HUD") == "1" && std::atoi(env("RGDS_ACTIVE_SCALE").c_str()) > 1;
    const int filter2d = std::atoi(env("RGDS_2D_FILTER").c_str());
    scaled_2d = env("RGDS_OWN_FF_HUD") == "1" && filter2d > 0 && filter2d < 4;
    enhanced_game_texture = scaled_3d || scaled_2d;
    live_shader = std::clamp(std::atoi(env("RGDS_SHADER").c_str()), 0, rgds::shader_count - 1);
    hd_live = env("RGDS_OWN_FF_HUD") == "1" && (env("RGDS_2D_FILTER") == "4" || env("RGDS_2D_FILTER") == "5");
    game_shader.hd_smooth = env("RGDS_2D_FILTER") == "5";
    if (hd_live) {
        std::fprintf(stderr, "RGDS: HD 2D%s on (filter %d)\n", game_shader.hd_smooth ? " smooth" : "",
                     live_shader.load());
    }
    opened = now();
    atomic_state_replace = core == "dsperate" && !state_slot.empty() && env("RGDS_STATE_ATOMIC_REPLACE") == "1";
    // RG DS Play writes <slot>.writing, flushes it and renames it over the slot, on the thread that runs this
    // bridge: a big PSP state blocks every tick until it is whole, so a replaced slot is taken at once.
    play_state_replace = core == "rgds-play" && !state_slot.empty();
    frame_stats.enabled = env("RGDS_FPS") == "1";
    stats_path = env("RGDS_FRAME_STATS");
    controls_global = env("RGDS_CONTROLS_GLOBAL");
    controls_local = env("RGDS_CONTROLS_FILE");
    load_controls();
    control_shortcut.mode = control_mapping.shortcut;
    control_shortcut.action = control_mapping.shortcut_action;
    volume_data = env("RGDS_VOLUME_DATA");
    block_path = control + ".blocked";
    if (!control.empty()) {
        unlink((control + ".manual").c_str()); // no manual is open yet
        unlink((control + ".companion").c_str());
    }
    command_file.path = control;
    resume_file.path = control + ".resume";
    volume_file.path = volume_data + "/volume.ini";
    hud_file.path = volume_data + "/session/volume-hud.ini";
}

bool input_blocked() {
    if (!shared_menu || control.empty()) {
        return false;
    }
    if (!on_event_thread()) {
        return blocked_shared.load(std::memory_order_relaxed);
    }
    auto time = now();
    if (time - block_poll_at >= 20 || !block_poll_at) {
        block_poll_at = time;
        RGDS_PROFILE(block_checks, 1);
        bool blocked = access(block_path.c_str(), F_OK) == 0;
        if (blocked && !blocked_cache) {
            release_controls();
            write_cheats(true);
            write_net();
        }
        blocked_cache = blocked;
        blocked_shared = blocked;
        update_resume();
    }
    return blocked_cache;
}

void shortcut_action(rgds::ShortcutAction action) {
    if (action == rgds::ShortcutAction::none || env("RGDS_MENU_EXTERNAL") == "1" || !shared_menu || control.empty()) {
        return;
    }
    std::ofstream file(control + (action == rgds::ShortcutAction::home ? ".home" : ".menu"));
    file << now() << '\n';
}

void request_game_menu() {
    if (env("RGDS_MENU_EXTERNAL") == "1" || !shared_menu || control.empty()) {
        return;
    }
    std::ofstream file(control + ".game-menu");
    file << now() << '\n';
}

void observe_shortcut(int source, bool down) {
    bool latched = control_shortcut.latched;
    auto action = control_shortcut.feed(source, down, now());
    if ((control_shortcut.latched && !latched) || action != rgds::ShortcutAction::none) {
        release_controls();
    }
    shortcut_action(action);
    if (control_shortcut.latched) {
        delayed_start_events.clear();
    }
}

void refresh_controls() {
    auto time = now();
    if (controls_poll_at && time - controls_poll_at < 250) {
        return;
    }
    controls_poll_at = time;
    std::array<long long, 8> next{};
    int at = 0;
    for (auto& path : {controls_global, controls_local}) {
        struct stat info{};
        if (!path.empty() && stat(path.c_str(), &info) == 0) {
#ifdef __APPLE__
            auto modified = info.st_mtimespec;
            auto changed = info.st_ctimespec;
#else
            auto modified = info.st_mtim;
            auto changed = info.st_ctim;
#endif
            next[at] = info.st_ino;
            next[at + 1] = info.st_size;
            next[at + 2] = modified.tv_sec * 1000000000LL + modified.tv_nsec;
            next[at + 3] = changed.tv_sec * 1000000000LL + changed.tv_nsec;
        }
        at += 4;
    }
    if (next != controls_stamp || !control_mapping.preset.size()) {
        release_controls();
        load_controls();
        controls_stamp = next;
        control_shortcut.mode = control_mapping.shortcut;
        control_shortcut.action = control_mapping.shortcut_action;
    }
}

int controller_button(int source) {
    constexpr int buttons[]{0, 1, 2, 3, 9, 10, 6, 4, 11, 12, 13, 14, -1, -1, 7, 8};
    if (source < 0 || source >= 16) {
        return -1;
    }
    return buttons[source];
}

int controller_source(int button) {
    for (int source = 0; source < 16; source++) {
        if (controller_button(source) == button) {
            return source;
        }
    }
    return button == SDL_CONTROLLER_BUTTON_GUIDE ? rgds::control_menu : -1;
}

// RGDS_LATENCY_TRACE=FILE (os/device-bench/game_latency.py): for each button press, CLOCK_MONOTONIC microseconds
// when the engine first read it down and of the next two presents (the frame being shown and the one that read it).
struct LatencyTrace {
    std::FILE* out = nullptr;
    std::mutex mutex;
    uint64_t seen = 0, first = 0;
    void* panel = nullptr; // presents are counted on one panel (each frame presents once per panel)
    bool held[16]{};

    static uint64_t clock_us() {
        timespec time{};
        clock_gettime(CLOCK_MONOTONIC, &time);
        return uint64_t(time.tv_sec) * 1000000 + time.tv_nsec / 1000;
    }

    LatencyTrace() {
        if (const char* path = std::getenv("RGDS_LATENCY_TRACE")) {
            out = std::fopen(path, "a");
        }
    }

    void button(int source, bool down) {
        if (!out || source < 0 || source >= 16) {
            return;
        }
        std::lock_guard<std::mutex> guard(mutex);
        if (down && !held[source] && !seen) {
            seen = clock_us();
        }
        held[source] = down;
    }

    // A button-down event the engine takes from SDL_PollEvent (DSCore reads its controller that way).
    void event(const SDL_Event& event) {
        if (!out) {
            return;
        }
        const bool press = event.type == SDL_CONTROLLERBUTTONDOWN || event.type == SDL_JOYBUTTONDOWN ||
                           (event.type == SDL_JOYHATMOTION && event.jhat.value != 0);
        if (!press) {
            return;
        }
        std::lock_guard<std::mutex> guard(mutex);
        if (!seen) {
            seen = clock_us();
        }
    }

    void present(void* source) {
        if (!out) {
            return;
        }
        std::lock_guard<std::mutex> guard(mutex);
        if (!panel) {
            panel = source;
        }
        if (!seen || source != panel) {
            return;
        }
        if (!first) {
            first = clock_us();
            return;
        }
        std::fprintf(out, "%llu %llu %llu\n", (unsigned long long)seen, (unsigned long long)first,
                     (unsigned long long)clock_us());
        std::fflush(out);
        seen = first = 0;
    }
} latency_trace;

bool joystick_source_down(SDL_Joystick* stick, int source) {
    static auto button = reinterpret_cast<Uint8 (*)(SDL_Joystick*, int)>(input_symbol("SDL_JoystickGetButton"));
    static auto hat = reinterpret_cast<Uint8 (*)(SDL_Joystick*, int)>(input_symbol("SDL_JoystickGetHat"));
    bool down = false;
    {
        NativeInputGuard guard(reading_native_buttons);
        if (mainline_joystick(stick)) {
            int raw = mainline_index(stick, rgds::MainlineControls::raw_button(source));
            down = button && raw >= 0 && button(stick, raw);
        } else {
            down = source >= 8 && source <= 11
                       ? hat && (hat(stick, 0) & rgds::hat_bit(source))
                       : button && rgds::physical_button(source) >= 0 && button(stick, rgds::physical_button(source));
        }
    }
    latency_trace.button(source, down);
    if (source == rgds::control_start) {
        observe_shortcut(source, down);
        return control_shortcut.visible_start(now());
    }
    return down;
}

bool controller_source_down(SDL_GameController* pad, int source) {
    static auto button = reinterpret_cast<Uint8 (*)(SDL_GameController*, SDL_GameControllerButton)>(
        input_symbol("SDL_GameControllerGetButton"));
    static auto axis = reinterpret_cast<Sint16 (*)(SDL_GameController*, SDL_GameControllerAxis)>(
        input_symbol("SDL_GameControllerGetAxis"));
    bool down = false;
    {
        NativeInputGuard guard(reading_native_buttons);
        down = source == 12 || source == 13 ? axis && axis(pad, source == 12 ? SDL_CONTROLLER_AXIS_TRIGGERLEFT
                                                                             : SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 16000
                                            : button && controller_button(source) >= 0 &&
                                                  button(pad, SDL_GameControllerButton(controller_button(source)));
    }
    latency_trace.button(source, down);
    if (source == rgds::control_start) {
        observe_shortcut(source, down);
        return control_shortcut.visible_start(now());
    }
    return down;
}

// A stick moved in a DS game: the logical buttons its directions are bound to go down and up as controller button
// events after it (already logical, as remap_event leaves them). The motion itself still reaches DSCore, whose pen
// follows the right stick; its own stick-as-D-pad is off (emulator_profiles.DS_INPUT_PROFILE).
void stick_events(const SDL_ControllerAxisEvent& motion) {
    auto& axes = stick_axes[motion.which];
    axes[motion.axis] = motion.value;
    auto& held = stick_held[motion.which];
    auto logical_down = [&](const std::array<bool, 8>& directions) {
        unsigned mask = 0;
        for (int d = 0; d < 8; d++) {
            const int logical = control_mapping.stick[d];
            if (directions[d] && logical >= 0 && logical < 12) {
                mask |= 1u << logical;
            }
        }
        return mask;
    };
    const unsigned before = logical_down(held);
    const int along[8] = {-axes[1], axes[1], -axes[0], axes[0], -axes[3], axes[3], -axes[2], axes[2]};
    for (int d = 0; d < 8; d++) {
        held[d] = rgds::stick_direction_down(along[d], held[d]);
    }
    const unsigned after = logical_down(held);
    const auto& physical = event_sources[motion.which];
    for (int logical = 0; logical < 12; logical++) {
        const bool was = before >> logical & 1, now_down = after >> logical & 1;
        const int source = control_mapping.source_for(logical), button = controller_button(logical);
        // A button the pad holds too stays down when the stick lets go of it.
        if (was == now_down || button < 0 || (!now_down && source >= 0 && source < 16 && physical[source])) {
            continue;
        }
        SDL_Event emitted{};
        emitted.type = now_down ? SDL_CONTROLLERBUTTONDOWN : SDL_CONTROLLERBUTTONUP;
        emitted.cbutton.which = motion.which;
        emitted.cbutton.timestamp = motion.timestamp;
        emitted.cbutton.button = Uint8(button);
        emitted.cbutton.state = now_down ? SDL_PRESSED : SDL_RELEASED;
        events.push_back(emitted);
    }
}

bool remap_event(SDL_Event& event) {
    if (event.type == SDL_CONTROLLERAXISMOTION && core == "dsperate" &&
        event.caxis.axis <= SDL_CONTROLLER_AXIS_RIGHTY) {
        stick_events(event.caxis);
    }
    if (event.type == SDL_CONTROLLERAXISMOTION &&
        (event.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT || event.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT)) {
        int source = event.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT ? 12 : 13,
            logical = control_mapping.logical_for(source);
        if (control_mapping.action_source(source)) {
            return false;
        }
        if (logical < 0) {
            return true;
        }
        auto key = std::make_pair(event.caxis.which, source);
        bool down = event.caxis.value > 16000;
        if (event_thresholds[key] == down) {
            return false;
        }
        event_thresholds[key] = down;
        SDL_Event mapped{};
        mapped.type = down ? SDL_CONTROLLERBUTTONDOWN : SDL_CONTROLLERBUTTONUP;
        mapped.cbutton.which = event.caxis.which;
        mapped.cbutton.timestamp = event.caxis.timestamp;
        mapped.cbutton.button = Uint8(controller_button(logical));
        mapped.cbutton.state = down ? SDL_PRESSED : SDL_RELEASED;
        event = mapped;
        return true;
    }
    bool joystick_button = event.type == SDL_JOYBUTTONDOWN || event.type == SDL_JOYBUTTONUP;
    bool controller_button_event = event.type == SDL_CONTROLLERBUTTONDOWN || event.type == SDL_CONTROLLERBUTTONUP;
    if (joystick_button || controller_button_event) {
        int source =
            joystick_button ? rgds::joystick_source(event.jbutton.button) : controller_source(event.cbutton.button);
        if (control_mapping.action_source(source)) {
            return false;
        }
        if (source == rgds::control_menu) {
            return false;
        }
        auto& held = event_sources[joystick_button ? event.jbutton.which : event.cbutton.which];
        if (source >= 0 && source < 16) {
            held[source] = joystick_button ? event.jbutton.state != 0 : event.cbutton.state != 0;
        }
        int logical = control_mapping.logical_for(source);
        if (logical < 0) {
            return source < 0 || source >= 12;
        }
        int target = joystick_button ? rgds::physical_button(logical) : controller_button(logical);
        if (target < 0) {
            if (joystick_button && logical >= 8 && logical <= 11) {
                Uint8 hat = 0;
                for (int direction = 8; direction < 12; direction++) {
                    int assigned = control_mapping.source_for(direction);
                    if (assigned >= 0 && assigned < 16 && held[assigned]) {
                        hat |= rgds::hat_bit(direction);
                    }
                }
                event.type = SDL_JOYHATMOTION;
                event.jhat.hat = 0;
                event.jhat.value = hat;
                return true;
            }
            return false;
        }
        if (joystick_button) {
            event.jbutton.button = Uint8(target);
        } else {
            event.cbutton.button = Uint8(target);
        }
        return true;
    }
    if (event.type == SDL_JOYHATMOTION) {
        auto old = event_hats[event.jhat.which];
        event_hats[event.jhat.which] = event.jhat.value;
        auto& held = event_sources[event.jhat.which];
        for (int source = 8; source < 12; source++) {
            held[source] = (event.jhat.value & rgds::hat_bit(source)) != 0;
        }
        Uint8 mapped = 0;
        for (int logical = 8; logical < 12; logical++) {
            int assigned = control_mapping.source_for(logical);
            if (assigned >= 0 && assigned < 16 && held[assigned]) {
                mapped |= rgds::hat_bit(logical);
            }
        }
        bool native_hat_route = false;
        for (int source = 8; source < 12; source++) {
            int logical = control_mapping.logical_for(source);
            int bit = rgds::hat_bit(source);
            bool down = (event.jhat.value & bit) != 0;
            if (logical >= 8 && logical <= 11) {
                native_hat_route = true;
            }
            if (!(logical >= 8 && logical <= 11) && logical >= 0 && bool(old & bit) != down) {
                SDL_Event emitted{};
                emitted.type = down ? SDL_JOYBUTTONDOWN : SDL_JOYBUTTONUP;
                emitted.jbutton.which = event.jhat.which;
                emitted.jbutton.button = Uint8(rgds::physical_button(logical));
                emitted.jbutton.state = down ? SDL_PRESSED : SDL_RELEASED;
                events.push_back(emitted);
            }
        }
        event.jhat.value = mapped;
        return native_hat_route || mapped != 0;
    }
    return true;
}

bool defer_start(const SDL_Event& event) {
    int source = -1;
    bool down = false;
    if (event.type == SDL_JOYBUTTONDOWN || event.type == SDL_JOYBUTTONUP) {
        source = rgds::joystick_source(event.jbutton.button);
        down = event.type == SDL_JOYBUTTONDOWN;
    } else if (event.type == SDL_CONTROLLERBUTTONDOWN || event.type == SDL_CONTROLLERBUTTONUP) {
        source = controller_source(event.cbutton.button);
        down = event.type == SDL_CONTROLLERBUTTONDOWN;
    }
    if (source != rgds::control_start) {
        return false;
    }
    observe_shortcut(source, down);
    if (control_shortcut.mode == "anbernic") {
        return false;
    }
    if (!control_shortcut.latched) {
        delayed_start_events.emplace_back(event, down ? now() + 150
                                                 : now() < control_shortcut.started + 150
                                                     ? control_shortcut.started + 310
                                                     : now());
    }
    return true;
}

void volume_feedback(unsigned long long time) {
    if (volume_data.empty() || (volume_poll_at && time - volume_poll_at < 80)) {
        return;
    }
    volume_poll_at = time;
    bool hud_changed = hud_file.refresh(), volume_changed = volume_file.refresh();
    if (!hud_changed && !volume_changed) {
        return;
    }
    int level = -1;
    std::string event;
    auto read = [&](const std::string& value, bool hud) {
        std::istringstream file(value);
        std::string line;
        while (std::getline(file, line)) {
            if (line.rfind("volume=", 0) == 0) {
                char* end = nullptr;
                long parsed = std::strtol(line.c_str() + 7, &end, 10);
                if (end && !*end && parsed >= 0 && parsed <= 100) {
                    level = int(parsed);
                }
            } else if (hud && line.rfind("token=", 0) == 0) {
                event = line.substr(6);
            }
        }
    };
    read(hud_file.value, true);
    read(volume_file.value, false);
    bool requested = !event.empty() && event != volume_token;
    if (level >= 0 && (requested || (watched_volume >= 0 && level != watched_volume))) {
        overlay_renderer.volume(level);
    }
    if (level >= 0) {
        watched_volume = level;
    }
    volume_token = event;
}

bool game_input(const SDL_Event& e) {
    return (e.type >= SDL_KEYDOWN && e.type <= SDL_TEXTINPUT) ||
           (e.type >= SDL_MOUSEMOTION && e.type <= SDL_MOUSEWHEEL) ||
           (e.type >= SDL_JOYAXISMOTION && e.type <= SDL_JOYBUTTONUP) ||
           (e.type >= SDL_CONTROLLERAXISMOTION && e.type <= SDL_CONTROLLERBUTTONUP) ||
           (e.type >= SDL_FINGERDOWN && e.type <= SDL_FINGERMOTION);
}

bool menu_event(const SDL_Event& e) {
    bool down = e.type == SDL_KEYDOWN || e.type == SDL_JOYBUTTONDOWN || e.type == SDL_CONTROLLERBUTTONDOWN;
    bool match = ((e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) &&
                  (e.key.keysym.sym == SDLK_AC_HOME || e.key.keysym.sym == SDLK_HOME ||
                   e.key.keysym.sym == SDLK_AC_BACK || e.key.keysym.sym == SDLK_MENU)) ||
                 ((e.type == SDL_JOYBUTTONDOWN || e.type == SDL_JOYBUTTONUP) && e.jbutton.button == 8) ||
                 ((e.type == SDL_CONTROLLERBUTTONDOWN || e.type == SDL_CONTROLLERBUTTONUP) &&
                  e.cbutton.button == SDL_CONTROLLER_BUTTON_GUIDE);
    if (match) {
        if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) {
            if (down && !e.key.repeat) {
                request_game_menu();
            }
        } else {
            observe_shortcut(rgds::control_menu, down);
        }
    }
    return match;
}

std::map<std::string, Stamp> stamps() {
    std::map<std::string, Stamp> result;
    std::error_code ec;
    if (!state_slot.empty()) {
        struct stat st{};
        RGDS_PROFILE(state_stats, 1);
        if (stat(state_slot.c_str(), &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) {
#ifdef __APPLE__
            auto modified = st.st_mtimespec;
            auto changed = st.st_ctimespec;
#else
            auto modified = st.st_mtim;
            auto changed = st.st_ctim;
#endif
            result[state_slot] = {static_cast<long long>(modified.tv_sec) * 1000000000 + modified.tv_nsec,
                                  static_cast<long long>(changed.tv_sec) * 1000000000 + changed.tv_nsec, st.st_size,
                                  static_cast<long long>(st.st_ino), static_cast<long long>(st.st_dev)};
        }
        return result;
    }
    if (state_dir.empty() || !fs::is_directory(state_dir, ec)) {
        return result;
    }
    for (auto& entry : fs::directory_iterator(state_dir, ec)) {
        auto path = entry.path();
        auto ext = path.extension().string();
        struct stat st{};
        RGDS_PROFILE(state_stats, 1);
        if ((ext == ".dss" || ext == ".sta") && stat(path.c_str(), &st) == 0 && st.st_size > 0) {
#ifdef __APPLE__
            auto modified = st.st_mtimespec;
            auto changed = st.st_ctimespec;
#else
            auto modified = st.st_mtim;
            auto changed = st.st_ctim;
#endif
            result[path.string()] = {static_cast<long long>(modified.tv_sec) * 1000000000 + modified.tv_nsec,
                                     static_cast<long long>(changed.tv_sec) * 1000000000 + changed.tv_nsec, st.st_size,
                                     static_cast<long long>(st.st_ino), static_cast<long long>(st.st_dev)};
        }
    }
    return result;
}

// A checkpoint button's save or load runs without the menu, so the lower panel says how it went.
std::string quick_token;

void quick_note(const std::string& state) {
    namespace hud = rgds::hud;
    std::error_code error;
    std::string words;
    if (state == "saved") {
        words = hud::word("RGDS_HUD_CHECKPOINT_SAVED", "Checkpoint saved");
    } else if (state == "load-dispatched") {
        words = hud::word("RGDS_HUD_CHECKPOINT_LOADED", "Checkpoint loaded");
    } else if (state == "save-failed" || state == "save-timeout" || state == "save-net") {
        words = hud::word("RGDS_HUD_SAVE_FAILED", "Could not save");
    } else if (state == "load-failed") {
        words = fs::is_regular_file(autostate, error) ? hud::word("RGDS_HUD_LOAD_FAILED", "Could not load")
                                                      : hud::word("RGDS_HUD_NO_CHECKPOINT", "No checkpoint yet");
    } else if (state == "quick-unavailable") {
        words = hud::word("RGDS_HUD_OWN_SAVES", "This game keeps no checkpoints");
    } else {
        return; // "saving", "load-requested": still under way
    }
    quick_token.clear();
    overlay_renderer.note(env("RGDS_GAME_TITLE"), words);
}

void answer(const char* state) {
    if (!quick_token.empty() && token == quick_token) {
        quick_note(state);
    }
    if (!control.empty()) {
        std::string path = control + ".result", pending = path + ".tmp";
        std::ofstream file(pending);
        file << "token=" << token << "\nstate=" << state << "\n";
        file.close();
        rename(pending.c_str(), path.c_str());
    }
    std::fprintf(stderr, "RGDS bridge: %s\n", state);
    std::fflush(stderr);
}

void inject(int action) {
    pulse = action;
    pulse_at = now();
    release_at = pulse_at + 160;
    SDL_Keycode key = action == 1 ? SDLK_F5 : action == 4 ? SDLK_TAB : SDLK_F7;
    for (bool down : {true, false}) {
        SDL_Event e{};
        e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
        e.key.keysym.sym = key;
        e.key.keysym.scancode = action == 1 ? SDL_SCANCODE_F5 : action == 4 ? SDL_SCANCODE_TAB : SDL_SCANCODE_F7;
        e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
        (action == 4 ? events : down ? events : releases).push_back(e);
    }
}

bool speed_locked() {
    static auto locked = reinterpret_cast<int (*)()>(dlsym(RTLD_DEFAULT, "rgds_speed_locked"));
    return locked && locked() != 0;
}

bool set_fast_forward(bool enabled) {
    if (core != "dsperate" && core != "rgds-play") {
        return false;
    }
    const bool locked = speed_locked();
    if (enabled && locked) {
        return false;
    }
    if (enabled != fast_forward) {
        // DSCore clears its own toggle when joining a session. Only reset the HUD here.
        if (!locked) {
            inject(4);
        }
        fast_forward = enabled;
    }
    // DSCore removed its own OSD, and RG DS Play never had one: the badge is ours for both.
    overlay_renderer.fast_forward(fast_forward && (env("RGDS_OWN_FF_HUD") == "1" || core == "rgds-play"));
    if (!control.empty()) {
        auto path = control + ".speed-state", pending = path + ".pending";
        std::ofstream file(pending);
        file << "active=" << fast_forward << '\n';
        file.close();
        rename(pending.c_str(), path.c_str());
    }
    return true;
}

void quit_events(bool checkpoint_saved = false) {
    SDL_Event e{};
    e.type = SDL_QUIT;
    events.push_back(e);
    quit_at = now();
    answer(checkpoint_saved ? "saved" : "quitting");
}

// DSCore with a local-wireless session live: it writes no save state (a state cannot carry the session), so an
// injected save key would only run out the 7 s timeout and strand the player on "Could not save" with no way to
// turn local wireless off (that relaunch saves first). The game's own save still flushes when the engine quits.
bool net_live() {
    static auto live = reinterpret_cast<int (*)()>(dlsym(RTLD_DEFAULT, "rgds_net_live"));
    return live && live() != 0;
}

void start_save(bool exit_after) {
    if (saving) {
        return;
    }
    if (net_live()) {
        failed = false;
        if (!exit_after) {
            answer("save-net");
            return;
        }
        if (!quitting) {
            quitting = true;
            quit_events();
        }
        return;
    }
    before = stamps();
    candidate.clear();
    if (!state_slot.empty()) {
        unlink((state_slot + ".skip").c_str());
    }
    saving = true;
    quitting = exit_after;
    failed = false;
    save_at = now();
    if (exit_after) {
        const auto title = env("RGDS_GAME_TITLE");
        overlay_renderer.busy(rgds::hud::word("RGDS_HUD_SAVING", "Saving your progress\u2026"),
                              title.empty() ? rgds::hud::word("RGDS_HUD_RETURNING", "Returning home\u2026") : title,
                              rgds::hud::word("RGDS_HUD_KEEP_ON", "Please keep your handheld on"));
        save_inject_at = save_at + busy_card_ms;
    } else {
        inject(1);
    }
    answer("saving");
}

void request_quit() {
    if (quitting || failed) {
        return;
    }
    if (autosave) {
        start_save(true);
    } else {
        quitting = true;
        quit_events();
    }
}

std::error_code copy_state(const std::string& source, const std::string& target) {
    std::error_code error;
    fs::create_directories(fs::path(target).parent_path(), error);
    if (error) {
        return error;
    }
    fs::copy_file(source, target + ".pending", fs::copy_options::overwrite_existing, error);
    if (error) {
        return error;
    }
    int fd = open((target + ".pending").c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return std::error_code(errno, std::generic_category());
    }
    int flushed = fsync(fd), cause = errno;
    close(fd);
    if (flushed < 0) {
        return std::error_code(cause, std::generic_category());
    }
    fs::rename(target + ".pending", target, error);
    if (error) {
        return error;
    }
    // Flush the rename too: a checkpoint must survive a clean power cycle.
    int directory = open(fs::path(target).parent_path().c_str(), O_RDONLY | O_CLOEXEC);
    if (directory < 0) {
        return std::error_code(errno, std::generic_category());
    }
    flushed = fsync(directory);
    cause = errno;
    close(directory);
    return flushed < 0 ? std::error_code(cause, std::generic_category()) : std::error_code{};
}

void start_load() {
    std::error_code error;
    if (autostate.empty() || state_slot.empty() || !fs::is_regular_file(autostate, error)) {
        answer("load-failed");
        return;
    }
    error = copy_state(autostate, state_slot);
    if (error) {
        answer("load-failed");
        return;
    }
    loading = true;
    load_at = now();
    inject(2);
    answer("load-requested");
}

unsigned long long elapsed(unsigned long long time, unsigned long long since) {
    return time >= since ? time - since : 0;
}

bool ds_control(bool blow) {
    if (core != "dsperate") {
        return false;
    }
    auto key = blow ? SDLK_m : SDLK_l;
    auto scan = blow ? SDL_SCANCODE_M : SDL_SCANCODE_L;
    for (bool down : {true, false}) {
        SDL_Event e{};
        e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
        e.key.keysym.sym = key;
        e.key.keysym.scancode = scan;
        e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
        if (blow && !down) {
            ds_mic_release = now() + 2000;
        } else {
            events.push_back(e);
        }
    }
    if (!blow) {
        ds_lid_reopen = now() + 2000;
    }
    return true;
}

std::string pending_graphics_token;
// park / unpark (RG DS Play, a Flash game behind Home): answered once the player's loop has done it.
std::string pending_park_token;
int pending_park = -1;
int pending_graphics_scale = 1, pending_graphics_smooth = 1, pending_graphics_skip = 0;
std::string pending_filter2d_token;
int pending_filter2d_mode = 0;
// Cheats (DSCore): the Action Replay codes the engine loaded for this cart,
// written to <control>.cheats for the game menu when the menu opens and after
// each toggle, so the menu lists them without asking the engine itself. The
// slow poll catches the cart (and its codes) arriving after the first ticks.
int cheats_listed = -1;
unsigned long long cheats_poll_at = 0;

std::string cheat_text(const char* value) {
    std::string text = value ? value : "";
    for (char& c : text) {
        if (c == '\n' || c == '\r' || c == '\t') {
            c = ' ';
        }
    }
    return text;
}

void write_cheats(bool force) {
    if (control.empty()) {
        return;
    }
    static auto count_fn = reinterpret_cast<int (*)()>(dlsym(RTLD_DEFAULT, "rgds_cheat_count"));
    static auto groups_fn = reinterpret_cast<int (*)()>(dlsym(RTLD_DEFAULT, "rgds_cheat_group_count"));
    static auto entry_fn =
        reinterpret_cast<int (*)(int, const char**, const char**, int*, int*)>(dlsym(RTLD_DEFAULT, "rgds_cheat_entry"));
    static auto group_fn = reinterpret_cast<int (*)(int, const char**, int*)>(dlsym(RTLD_DEFAULT, "rgds_cheat_group"));
    const int count = count_fn && entry_fn ? std::max(0, count_fn()) : 0;
    if (!force && count == cheats_listed) {
        return;
    }
    cheats_listed = count;
    const int groups = count && groups_fn && group_fn ? std::max(0, groups_fn()) : 0;
    std::string path = control + ".cheats", pending = path + ".pending";
    std::ofstream file(pending);
    file << "count=" << count << "\ngroups=" << groups << '\n';
    for (int g = 0; g < groups; g++) {
        const char* name = nullptr;
        int exclusive = 0;
        if (group_fn(g, &name, &exclusive)) {
            file << "group_" << g << '=' << cheat_text(name) << "\ngroup_" << g << "_exclusive=" << exclusive << '\n';
        }
    }
    for (int i = 0; i < count; i++) {
        const char* name = nullptr;
        const char* description = nullptr;
        int group = -1, state = 0;
        if (entry_fn(i, &name, &description, &group, &state)) {
            file << "cheat_" << i << '=' << cheat_text(name) << "\ncheat_" << i
                 << "_description=" << cheat_text(description) << "\ncheat_" << i << "_group=" << group << "\ncheat_"
                 << i << "_state=" << state << '\n';
        }
    }
    file.close();
    rename(pending.c_str(), path.c_str());
}

// Local wireless (DSCore): the live session, written to <control>.net for the game menu when the menu opens:
// "live=1", then the engine's rgds_net_info lines (role, one player line each). "live=0" outside a session, and
// with an engine that has no session hook, so the menu never shows a session from an older run.
void write_net() {
    if (control.empty()) {
        return;
    }
    static auto info_fn = reinterpret_cast<int (*)(char*, int)>(dlsym(RTLD_DEFAULT, "rgds_net_info"));
    std::string text = net_live() ? "live=1\n" : "live=0\n";
    if (net_live() && info_fn) {
        char buffer[2048];
        info_fn(buffer, sizeof buffer);
        text += buffer;
    }
    const std::string path = control + ".net", pending = path + ".pending";
    {
        std::ofstream file(pending);
        file << text;
    }
    rename(pending.c_str(), path.c_str());
}

// Rewind (docs/REWIND.md#how-it-works): the engine's moments (rgds_rewind_* in DSCore and RG DS Play) written beside
// the control file for the game menu's Rewind screen, in play/src/app/moments.hpp's format. All between frames, here.
void write_file_atomic_bytes(const std::string& path, const std::string& bytes) {
    const std::string pending = path + ".pending";
    {
        std::ofstream file(pending, std::ios::binary | std::ios::trunc);
        file.write(bytes.data(), std::streamsize(bytes.size()));
    }
    rename(pending.c_str(), path.c_str());
}

void put32(std::string& out, uint32_t v) {
    for (int i = 0; i < 4; i++) {
        out.push_back(char((v >> (8 * i)) & 0xFF));
    }
}

// Where the pictures go: RAM on RG DS OS (/run/rgds), beside the control file elsewhere (moments.hpp).
std::string rewind_files() {
    struct stat st{};
    if (stat("/run/rgds", &st) == 0 && S_ISDIR(st.st_mode) && access("/run/rgds", W_OK) == 0) {
        return "/run/rgds/rewind";
    }
    return control + ".rewind";
}

bool write_rewind(unsigned now_id) {
    static auto count_fn = reinterpret_cast<int (*)()>(dlsym(RTLD_DEFAULT, "rgds_rewind_count"));
    static auto rate_fn = reinterpret_cast<double (*)()>(dlsym(RTLD_DEFAULT, "rgds_rewind_rate"));
    static auto moment_fn =
        reinterpret_cast<int (*)(int, unsigned*, unsigned*, unsigned long long*, int*, int*, const uint32_t**)>(
            dlsym(RTLD_DEFAULT, "rgds_rewind_moment"));
    if (control.empty() || !count_fn || !moment_fn) {
        return false;
    }
    const int count = std::max(0, count_fn());
    std::ostringstream list;
    const std::string files = rewind_files();
    list << "now=" << now_id << "\nrate=" << (rate_fn ? rate_fn() : 60.0) << "\nfiles=" << files << "\ncount=" << count
         << '\n';
    // Sized once (tens of MB for a Play game): no doubling string copying the pictures again in the game's process.
    size_t total = 8;
    for (int i = 0; i < count; i++) {
        int w = 0, h = 0;
        const uint32_t* px = nullptr;
        if (moment_fn(i, nullptr, nullptr, nullptr, &w, &h, &px) && px && w > 0 && h > 0 && w <= 1024 && h <= 1024) {
            total += size_t(w) * size_t(h) * 4;
        }
        total += 12;
    }
    std::string thumbs;
    thumbs.reserve(total);
    thumbs = "RGRW";
    put32(thumbs, uint32_t(count));
    for (int i = 0; i < count; i++) {
        unsigned id = 0, parent = 0;
        unsigned long long position = 0;
        int w = 0, h = 0;
        const uint32_t* px = nullptr;
        if (!moment_fn(i, &id, &parent, &position, &w, &h, &px)) {
            w = h = 0;
            px = nullptr;
        }
        list << "moment_" << i << '=' << id << ' ' << parent << ' ' << position << '\n';
        if (!px || w <= 0 || h <= 0 || w > 1024 || h > 1024) {
            w = h = 0;
        }
        put32(thumbs, id);
        put32(thumbs, uint32_t(w));
        put32(thumbs, uint32_t(h));
        if (w && h) {
            thumbs.append(reinterpret_cast<const char*>(px), size_t(w) * size_t(h) * 4);
        }
    }
    // The pictures first: the list's arrival is what the menu waits on.
    write_file_atomic_bytes(files + ".thumbs", thumbs);
    write_file_atomic_bytes(control + ".rewind", list.str());
    return true;
}

bool write_rewind_shown(unsigned id) {
    static auto show_fn = reinterpret_cast<int (*)(unsigned, int*, int*, int*, const uint32_t**)>(
        dlsym(RTLD_DEFAULT, "rgds_rewind_show"));
    int screens = 0, w = 0, h = 0;
    const uint32_t* px = nullptr;
    if (control.empty() || !show_fn || !show_fn(id, &screens, &w, &h, &px) || !px || screens < 1 || screens > 2 ||
        w <= 0 || h <= 0 || w > 2048 || h > 2048) {
        return false;
    }
    std::string out = "RGRS";
    put32(out, id);
    put32(out, uint32_t(screens));
    put32(out, uint32_t(w));
    put32(out, uint32_t(h));
    out.append(reinterpret_cast<const char*>(px), size_t(screens) * size_t(w) * size_t(h) * 4);
    write_file_atomic_bytes(rewind_files() + ".shown", out);
    return true;
}

void tick(bool graphics_safe = false) {
    initialize();
    if (core.empty() || !on_event_thread()) {
        return;
    }
    if (int outcome = shader_outcome.exchange(0)) {
        shader_result(outcome == 1);
    }
    auto time = now();
    if (ds_mic_release && time >= ds_mic_release) {
        SDL_Event e{};
        e.type = SDL_KEYUP;
        e.key.keysym.sym = SDLK_m;
        e.key.keysym.scancode = SDL_SCANCODE_M;
        e.key.state = SDL_RELEASED;
        events.push_back(e);
        ds_mic_release = 0;
    }
    if (ds_lid_reopen && time >= ds_lid_reopen) {
        for (bool down : {true, false}) {
            SDL_Event e{};
            e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
            e.key.keysym.sym = SDLK_l;
            e.key.keysym.scancode = SDL_SCANCODE_L;
            e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
            events.push_back(e);
        }
        ds_lid_reopen = 0;
    }
    if (fast_forward && speed_locked()) {
        set_fast_forward(false);
    }
    refresh_controls();
    input_blocked();
    shortcut_action(control_shortcut.poll(time));
    if (control_shortcut.latched) {
        delayed_start_events.clear();
    }
    while (!delayed_start_events.empty() && time >= delayed_start_events.front().second) {
        auto event = delayed_start_events.front().first;
        delayed_start_events.pop_front();
        if (remap_event(event)) {
            events.push_back(event);
        }
    }
    volume_feedback(time);
    if (!releases.empty() && time >= release_at) {
        events.insert(events.end(), releases.begin(), releases.end());
        releases.clear();
    }
    if (!control.empty() && (time - command_poll_at >= 25 || !command_poll_at)) {
        command_poll_at = time;
        if (speed_request.path.empty()) {
            speed_request.path = control + ".speed-request";
        }
        if (speed_request.refresh()) {
            std::istringstream file(speed_request.value);
            std::string line, id, action;
            while (std::getline(file, line)) {
                if (line.rfind("token=", 0) == 0) {
                    id = line.substr(6);
                }
                if (line.rfind("action=", 0) == 0) {
                    action = line.substr(7);
                }
            }
            if (!id.empty() && id != speed_token) {
                speed_token = id;
                if (action == "fast-forward-off") {
                    set_fast_forward(false);
                } else if (!input_blocked() && action == "fast-forward-on") {
                    set_fast_forward(true);
                } else if (!input_blocked() && action == "fast-forward-toggle") {
                    set_fast_forward(!fast_forward);
                }
            }
        }
        if (command_file.refresh()) {
            std::istringstream file(command_file.value);
            std::string id, command;
            // The command is the rest of the line: a picture frame's name may hold spaces.
            if (file >> id && std::getline(file >> std::ws, command)) {
                command.erase(command.find_last_not_of(" \t\r") + 1);
            }
            if (!id.empty() && !command.empty() && id != last_token) {
                last_token = token = id;
                if (command == "ds:blow" || command == "ds:lid") {
                    answer(ds_control(command == "ds:blow") ? "ds-applied" : "ds-unavailable");
                } else if (command == "manual:1") {
                    answer(open_manual() ? "manual-opened" : "manual-unavailable");
                } else if (command == "manual:0") {
                    close_manual();
                    answer("manual-closed");
                } else if (command == "companion:1") {
                    answer(open_companion() ? "companion-opened" : "companion-unavailable");
                } else if (command == "companion:0") {
                    close_companion();
                    answer("companion-closed");
                } else if (command.rfind("online:", 0) == 0) {
                    // online:<0|1|2> (off, Wiimmfi, WiiLink WFC): DSCore swaps the network behind its access
                    // point at once, between frames on this thread. Unavailable: the supervisor relaunches.
                    int mode = -1;
                    char extra = 0;
                    auto apply = reinterpret_cast<int (*)(int)>(dlsym(RTLD_DEFAULT, "rgds_set_online"));
                    bool valid =
                        std::sscanf(command.c_str(), "online:%d%c", &mode, &extra) == 1 && mode >= 0 && mode <= 2;
                    answer(valid && apply && apply(mode) ? "online-applied" : "online-unavailable");
                } else if (command == "park" || command == "unpark" || command.rfind("unpark:", 0) == 0) {
                    // park: the player lets go of the panels, its sound and its log, and idles to be stopped;
                    // unpark[:LOG]: it takes them back (its log to LOG from then on).
                    auto park = reinterpret_cast<int (*)(int, const char*)>(dlsym(RTLD_DEFAULT, "rgds_play_park"));
                    const int on = command == "park";
                    const std::string log = command.rfind("unpark:", 0) == 0 ? command.substr(7) : "";
                    if (park && park(on, log.empty() ? nullptr : log.c_str())) {
                        pending_park_token = id;
                        pending_park = on;
                    } else {
                        answer(on ? "park-unavailable" : "unpark-failed");
                    }
                } else if (command == "save") {
                    start_save(false);
                } else if (command == "load") {
                    start_load();
                } else if (command == "quick-save") {
                    quick_token = id;
                    start_save(false);
                } else if (command == "quick-load") {
                    quick_token = id;
                    start_load();
                } else if (command == "quick-none") {
                    quick_token = id;
                    answer("quick-unavailable");
                } else if (command == "save-quit") {
                    start_save(true);
                } else if (command == "quit") {
                    failed = false;
                    request_quit();
                } else if (command == "quit-discard") {
                    // Leave without a checkpoint; the previous auto-save stays as it was.
                    failed = false;
                    if (!quitting) {
                        quitting = true;
                        quit_events();
                    }
                } else if (command == "fps:0" || command == "fps:1") {
                    std::lock_guard<std::mutex> guard(stats_mutex);
                    frame_stats.enabled = command == "fps:1";
                    frame_stats.reset();
                    game_rate.reset();
                    stats_source = nullptr;
                    overlay_renderer.fps(frame_stats.enabled ? 0 : -1);
                    answer(frame_stats.enabled ? "fps-on" : "fps-off");
                } else if (command == "threaded:0" || command == "threaded:1") {
                    // No engine left has live 3D threading (it was melonDS only).
                    answer("threaded-failed");
                } else if (command.rfind("graphics:", 0) == 0) {
                    int scale = 0, smooth = 0, skip = 0;
                    char extra = 0;
                    auto apply =
                        env("RGDS_OWN_FF_HUD") == "1"
                            ? reinterpret_cast<int (*)(int, int, int)>(dlsym(RTLD_DEFAULT, "rgds_set_graphics"))
                            : nullptr;
                    bool valid =
                        std::sscanf(command.c_str(), "graphics:%d:%d:%d%c", &scale, &smooth, &skip, &extra) == 3 &&
                        ((scale >= 0 && scale <= 5) || scale == 25) && smooth >= 0 && smooth <= 1 && skip >= 0 &&
                        skip <= 3;
                    if (valid && apply) {
                        pending_graphics_token = id;
                        pending_graphics_scale = scale;
                        pending_graphics_smooth = smooth;
                        pending_graphics_skip = skip;
                    } else {
                        answer("graphics-failed");
                    }
                } else if (command == "adaptive:0" || command == "adaptive:1") {
                    auto apply = env("RGDS_OWN_FF_HUD") == "1"
                                     ? reinterpret_cast<int (*)(int)>(dlsym(RTLD_DEFAULT, "rgds_set_adaptive"))
                                     : nullptr;
                    bool on = command == "adaptive:1";
                    answer(apply && apply(on) ? (on ? "adaptive-on" : "adaptive-off") : "adaptive-failed");
                } else if (command.rfind("play-graphics:", 0) == 0) {
                    // RG DS Play: play-graphics:<fit>:<second>:<frame>, a view change the player takes up
                    // between frames (fit 0 sharp, 1 whole pixels, 2 smooth, 3 for 4:3; second 0 companion, 1 off, 2 swap;
                    // frame a built-in style's name or a picture frame's; the player checks it).
                    int fit = -1, second = -1, used = 0;
                    auto apply = core == "rgds-play" ? reinterpret_cast<int (*)(int, int, const char*)>(
                                                           dlsym(RTLD_DEFAULT, "rgds_play_set_graphics"))
                                                     : nullptr;
                    bool valid =
                        std::sscanf(command.c_str(), "play-graphics:%d:%d:%n", &fit, &second, &used) == 2 && used > 0;
                    const std::string frame = valid ? command.substr(size_t(used)) : std::string();
                    valid = valid && !frame.empty() && frame.size() <= 64 && frame.find('/') == std::string::npos;
                    answer(valid && apply && apply(fit, second, frame.c_str()) ? "play-graphics-applied"
                                                                               : "play-graphics-failed");
                } else if (command.rfind("play-color:", 0) == 0) {
                    // RG DS Play: play-color:<palette>:<correction>, indexes into the player's lists
                    // (ui/colour.hpp); the player checks the range and takes it up between frames.
                    int palette = -1, correction = -1;
                    char extra = 0;
                    auto apply = core == "rgds-play"
                                     ? reinterpret_cast<int (*)(int, int)>(dlsym(RTLD_DEFAULT, "rgds_play_set_color"))
                                     : nullptr;
                    const bool valid =
                        std::sscanf(command.c_str(), "play-color:%d:%d%c", &palette, &correction, &extra) == 2;
                    answer(valid && apply && apply(palette, correction) ? "play-color-applied" : "play-color-failed");
                } else if (command.rfind("filter2d:", 0) == 0) {
                    int mode = -1;
                    char extra = 0;
                    auto apply = env("RGDS_OWN_FF_HUD") == "1"
                                     ? reinterpret_cast<int (*)(int)>(dlsym(RTLD_DEFAULT, "rgds_set_filter2d"))
                                     : nullptr;
                    bool valid =
                        std::sscanf(command.c_str(), "filter2d:%d%c", &mode, &extra) == 1 && mode >= 0 && mode <= 5;
                    if (valid && apply) {
                        pending_filter2d_token = id;
                        pending_filter2d_mode = mode;
                    } else {
                        answer("filter2d-failed");
                    }
                } else if (command.rfind("cheat:", 0) == 0) {
                    // cheat:<index>:<0|1>; applied at once (between frames, on this thread) and the list rewritten before the answer.
                    int index = -1, on = -1;
                    char extra = 0;
                    auto apply = reinterpret_cast<int (*)(int, int)>(dlsym(RTLD_DEFAULT, "rgds_set_cheat"));
                    bool valid = std::sscanf(command.c_str(), "cheat:%d:%d%c", &index, &on, &extra) == 2 &&
                                 index >= 0 && (on == 0 || on == 1);
                    if (valid && apply && apply(index, on)) {
                        write_cheats(true);
                        answer(on ? "cheat-on" : "cheat-off");
                    } else {
                        answer("cheat-failed");
                    }
                } else if (command == "rewind-open") {
                    // The menu's Rewind screen: a moment now, then every moment kept, listed beside the control file.
                    auto open_fn = reinterpret_cast<unsigned (*)()>(dlsym(RTLD_DEFAULT, "rgds_rewind_open"));
                    const unsigned now_id = open_fn ? open_fn() : 0;
                    bool listed = false;
                    try {
                        listed = now_id && write_rewind(now_id);
                    } catch (const std::exception& e) { // out of memory, say: no Rewind this time, the game goes on
                        std::fprintf(stderr, "RG DS rewind: cannot list the moments: %s\n", e.what());
                    }
                    // Not listed after a moment was marked: the engine lets "now" go by itself at its next frame.
                    answer(listed ? "rewind-ready" : "rewind-unavailable");
                } else if (command.rfind("rewind-show:", 0) == 0 || command.rfind("rewind-play:", 0) == 0 ||
                           command.rfind("rewind-back:", 0) == 0) {
                    // rewind-show:<id> loads a moment for a look (its screens to <control>.rewind.shown);
                    // rewind-play:<id> plays from it; rewind-back:<id> returns to now (the id rewind-open gave).
                    const size_t colon = command.find(':');
                    char* end = nullptr;
                    const unsigned long id = std::strtoul(command.c_str() + colon + 1, &end, 10);
                    const bool valid = end && !*end && id > 0 && id < 0xFFFFFFFFul;
                    const std::string verb = command.substr(0, colon);
                    if (verb == "rewind-show") {
                        answer(valid && write_rewind_shown(unsigned(id)) ? "rewind-shown" : "rewind-failed");
                    } else {
                        auto jump_fn =
                            reinterpret_cast<int (*)(unsigned, int)>(dlsym(RTLD_DEFAULT, "rgds_rewind_jump"));
                        const bool play = verb == "rewind-play";
                        answer(valid && jump_fn && jump_fn(unsigned(id), play ? 1 : 0)
                                   ? (play ? "rewind-played" : "rewind-back")
                                   : "rewind-failed");
                    }
                } else if (command == "fast-forward") {
                    if (!set_fast_forward(!fast_forward)) {
                        answer("fast-forward-unavailable");
                    } else {
                        answer(fast_forward ? "fast-forward-on" : "fast-forward-off");
                    }
                } else if (command.rfind("shader:", 0) == 0) {
                    char* end = nullptr;
                    long value = std::strtol(command.c_str() + 7, &end, 10);
                    int selected = int(value);
                    if (end == command.c_str() + 7 || !end || *end || value < 0 || value >= rgds::shader_count) {
                        answer("shader-failed");
                    } else if (direct_present && engine_screen_filter(selected)) {
                        // DSCore draws this one itself on its direct present (screen_filter.h), from the next frame
                        live_shader = 0;
                        shader_waiting = false;
                        answer("shader-applied");
                    } else if (selected > 0 && direct_present) {
                        answer("shader-restart-required");
                    } else if (selected >= 0 && selected < rgds::shader_count) {
                        if (!shader_waiting) {
                            previous_shader = live_shader;
                        }
                        live_shader = selected;
                        shader_requested_at = time;
                        shader_waiting = selected > 0;
                        answer(shader_waiting ? "shader-applying" : "shader-applied");
                    } else {
                        answer("shader-failed");
                    }
                }
            }
        }
    }
    if (shader_waiting && elapsed(time, shader_requested_at) >= 1500) {
        shader_waiting = false;
        live_shader = previous_shader;
        answer("shader-failed");
    }
    if (!control.empty() && (time - cheats_poll_at >= 1000 || !cheats_poll_at)) {
        cheats_poll_at = time;
        write_cheats();
    }
    if (autoload && time - opened >= 4000 && core != "dsperate") {
        autoload = false;
        inject(2);
        answer("autoload-requested");
    }
    if (loading && elapsed(time, load_at) >= 600) {
        loading = false;
        answer("load-dispatched");
    }
    // RG DS Play with a tape still loading: no state worth keeping, so the last checkpoint stays.
    if (saving && !state_slot.empty() && time - stamp_poll_at >= 50 && unlink((state_slot + ".skip").c_str()) == 0) {
        saving = false;
        if (quitting) {
            quit_events();
        } else {
            answer("save-failed");
        }
    }
    if (saving && save_inject_at && time >= save_inject_at) {
        save_inject_at = 0;
        save_at = time; // the engine's own write starts now: the settle and timeout clocks with it
        inject(1);
    }
    if (saving && (time - stamp_poll_at >= 50 || !stamp_poll_at)) {
        stamp_poll_at = time;
        auto current = stamps();
        std::string fresh;
        for (auto& item : current) {
            if ((state_slot.empty() || item.first == state_slot) &&
                (!before.count(item.first) || before[item.first] != item.second)) {
                fresh = item.first;
            }
        }
        if (!fresh.empty()) {
            if (candidate != fresh || candidate_stamp != current[fresh]) {
                candidate = fresh;
                candidate_stamp = current[fresh];
                candidate_at = time;
            }
            // Only the verified DSperate writer promises close + atomic rename.
            // A partial .tmp, an old slot, or an in-place modification cannot
            // satisfy that contract. Other engines retain their stability wait.
            struct stat temporary{};
            const bool replaced =
                !before.count(fresh) || before[fresh][3] != current[fresh][3] || before[fresh][4] != current[fresh][4];
            const bool complete = atomic_state_replace && replaced && lstat((fresh + ".tmp").c_str(), &temporary) < 0 &&
                                  errno == ENOENT && rgds::complete_dsperate_state(fresh);
            const bool renamed = play_state_replace && replaced &&
                                 lstat((fresh + ".writing").c_str(), &temporary) < 0 && errno == ENOENT;
            const bool settled = elapsed(time, candidate_at) >= 350 && elapsed(time, save_at) >= 600;
            if (atomic_state_replace ? complete : renamed || settled) {
                std::error_code error;
                if (!autostate.empty()) {
                    error = copy_state(candidate, autostate);
                }
                saving = false;
                if (error) {
                    failed = true;
                    quitting = false;
                    answer("save-failed");
                } else {
                    if (quitting) {
                        quit_events(true);
                    } else {
                        answer("saved");
                    }
                }
            }
        }
        if (saving && elapsed(time, save_at) > 7000) {
            saving = false;
            quitting = false;
            failed = true;
            answer("save-timeout");
        }
    }
    // RenderPresent may be between the top and bottom screen. Only the
    // frontend's event loop can replace resources without invalidating a
    // framebuffer pointer that the current presentation still needs.
    if (pending_park >= 0) {
        static auto parked = reinterpret_cast<int (*)()>(dlsym(RTLD_DEFAULT, "rgds_play_parked"));
        if (parked && parked() == pending_park) {
            token = pending_park_token;
            answer(pending_park ? "parked" : "unparked");
            pending_park = -1;
            pending_park_token.clear();
        }
    }
    if (graphics_safe && !pending_graphics_token.empty()) {
        auto apply = reinterpret_cast<int (*)(int, int, int)>(dlsym(RTLD_DEFAULT, "rgds_set_graphics"));
        token = pending_graphics_token;
        pending_graphics_token.clear();
        bool ok = apply && apply(pending_graphics_scale, pending_graphics_smooth, pending_graphics_skip);
        if (ok) {
            scaled_3d = pending_graphics_scale != 1; // 0: Automatic, 2x to 4x
            graphics_texture_changed(scaled_3d || scaled_2d);
        }
        answer(ok ? "graphics-applied" : "graphics-failed");
    }
    if (graphics_safe && !pending_filter2d_token.empty()) {
        auto apply = reinterpret_cast<int (*)(int)>(dlsym(RTLD_DEFAULT, "rgds_set_filter2d"));
        token = pending_filter2d_token;
        pending_filter2d_token.clear();
        const bool ok = apply && apply(pending_filter2d_mode);
        if (ok) {
            scaled_2d = pending_filter2d_mode > 0 && pending_filter2d_mode < 4;
            graphics_texture_changed(scaled_3d || scaled_2d);
            game_shader.hd_smooth = pending_filter2d_mode == 5;
            hd_live = pending_filter2d_mode >= 4;
        }
        answer(ok ? "filter2d-applied" : "filter2d-failed");
    }
}
}

__attribute__((constructor)) static void bridge_loaded() {
    std::fprintf(stderr, "RGDS bridge loaded: %s\n", std::getenv("RGDS_CORE") ? std::getenv("RGDS_CORE") : "unknown");
    std::fflush(stderr);
}

// SDL's playback thread wakes once per device period and must refill the
// shared dmix ring before it drains. With a 2048-frame request the period
// equals the whole 2048-frame ring, so every write waits for an empty ring and
// any scheduling delay underruns (audible crackle in busy 3D scenes). Queue-mode
// engines (no callback) keep their own queue, so a 512-frame period only adds
// headroom. The thread also gets a modest nice boost on the busy aux core.
static void boost_audio_threads() {
    DIR* tasks = opendir("/proc/self/task");
    if (!tasks) {
        return;
    }
    while (auto* entry = readdir(tasks)) {
        if (entry->d_name[0] < '0' || entry->d_name[0] > '9') {
            continue;
        }
        char path[64];
        std::snprintf(path, sizeof(path), "/proc/self/task/%s/comm", entry->d_name);
        char name[32]{};
        FILE* file = std::fopen(path, "r");
        if (!file) {
            continue;
        }
        if (!std::fgets(name, sizeof(name), file)) {
            name[0] = 0;
        }
        std::fclose(file);
        if (!std::strncmp(name, "SDLAudioP", 9)) {
            setpriority(PRIO_PROCESS, id_t(std::atoi(entry->d_name)), -10);
        }
    }
    closedir(tasks);
}

extern "C" SDL_AudioDeviceID SDL_OpenAudioDevice(const char* device, int capture, const SDL_AudioSpec* desired,
                                                 SDL_AudioSpec* obtained, int changes) {
    using Fn = SDL_AudioDeviceID (*)(const char*, int, const SDL_AudioSpec*, SDL_AudioSpec*, int);
    static auto next = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "SDL_OpenAudioDevice"));
    SDL_AudioSpec adjusted{};
    const SDL_AudioSpec* request = desired;
    const char* shared = std::getenv("RGDS_SHARED_AUDIO");
    if (desired && !capture && !desired->callback && desired->samples > 512 && shared && !std::strcmp(shared, "1") &&
        !std::getenv("RGDS_AUDIO_LARGE_PERIOD")) {
        adjusted = *desired;
        adjusted.samples = 512;
        request = &adjusted;
    }
    auto id = next ? next(device, capture, request, obtained, changes) : 0;
    if (id && !capture) {
        sync_volume();
        boost_audio_threads();
    }
    return id;
}

extern "C" void SDL_PauseAudioDevice(SDL_AudioDeviceID device, int paused) {
    using Fn = void (*)(SDL_AudioDeviceID, int);
    static auto next = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "SDL_PauseAudioDevice"));
    if (next && (paused || sync_volume())) {
        next(device, paused);
    }
}

extern "C" int snd_pcm_open(void** pcm, const char* name, int stream, int mode) {
    using Fn = int (*)(void**, const char*, int, int);
    static auto next = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "snd_pcm_open"));
    int result = next ? next(pcm, name, stream, mode) : -5;
    if (result == 0 && stream == 0 && !sync_volume()) {
        using Close = int (*)(void*);
        auto close = reinterpret_cast<Close>(dlsym(RTLD_NEXT, "snd_pcm_close"));
        if (close) {
            close(*pcm);
        }
        *pcm = nullptr;
        return -5;
    }
    return result;
}

void shader_result(bool applied) {
    if (shader_waiting) {
        shader_waiting = false;
        if (!applied) {
            live_shader = previous_shader;
        }
        answer(applied ? "shader-applied" : "shader-failed");
    } else if (!applied && live_shader) {
        live_shader = 0;
        std::fprintf(stderr, "RGDS: shader unavailable on this renderer; keeping original pixels\n");
        std::fflush(stderr);
    }
}

// Use a single presentation source; dual panels and SDL's nested GL swap must
// never double the displayed FPS. Timing/file publication runs only when enabled.
void measure_present(void* source) {
    latency_trace.present(source);
    if (!frame_stats.enabled) {
        return;
    }
    std::lock_guard<std::mutex> guard(stats_mutex);
    if (!stats_source) {
        stats_source = source;
    }
    if (stats_source != source) {
        return;
    }
    timespec time{};
    clock_gettime(CLOCK_MONOTONIC, &time);
    const auto us = uint64_t(time.tv_sec) * 1000000 + time.tv_nsec / 1000;
    const bool blocked = input_blocked();
    if (stats_resumed.exchange(false)) {
        frame_stats.pause();
        game_rate.reset();
    }
    static auto native_frames =
        core == "dsperate" ? reinterpret_cast<uint32_t (*)()>(dlsym(RTLD_DEFAULT, "rgds_emulated_frames")) : nullptr;
    const bool game_counter = native_frames != nullptr;
    if (game_counter && game_rate.sample(us, native_frames(), blocked)) {
        overlay_renderer.fps(game_rate.fps, true);
    }
    if (frame_stats.present(us, blocked)) {
        if (!game_counter) {
            overlay_renderer.fps(frame_stats.fps());
        }
        frame_stats.write(stats_path, game_counter ? game_rate.fps : -1);
    }
}

// Flush SDL explicitly before binding a native texture for the owned GL draw.
// The effect replaces a native DS copy, before menus/HUD and before swap.
extern "C" SDL_Window* SDL_CreateWindow(const char* title, int x, int y, int w, int h, Uint32 flags) {
    using Fn = decltype(&SDL_CreateWindow);
    static auto next = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "SDL_CreateWindow"));
    auto* window = next ? next(title, x, y, w, h, flags) : nullptr;
    if (window && independent_wayland() && title && std::strncmp(title, "DSperate", 8) == 0) {
        panel_roles[window] = std::strstr(title, "Bottom") ? "org.rgds.bottom" : "org.rgds.top";
    }
    return window;
}

extern "C" SDL_Renderer* SDL_CreateRenderer(SDL_Window* window, int index, Uint32 flags) {
    using Fn = decltype(&SDL_CreateRenderer);
    static auto next = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "SDL_CreateRenderer"));
    auto* renderer = next ? next(window, index, flags) : nullptr;
    auto role = panel_roles.find(window);
    if (renderer && role != panel_roles.end() && !rgds::wayland_role(window, role->second.c_str(), RTLD_NEXT)) {
        std::fprintf(stderr, "RGDS: could not assign emulator panel to Wayland output\n");
    }
    return renderer;
}

extern "C" void SDL_DestroyWindow(SDL_Window* window) {
    using Fn = decltype(&SDL_DestroyWindow);
    static auto next = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "SDL_DestroyWindow"));
    panel_roles.erase(window);
    if (next) {
        next(window);
    }
}

// The reader on the lower window's renderer (DSCore's renderer path: a screen filter, or a desktop), over the black
// frame the engine drew for it.
struct ManualTexture {
    SDL_Texture* texture = nullptr;
    int w = 0, h = 0;
    uint64_t serial = 0;
    std::vector<uint32_t> px;
};

std::map<SDL_Renderer*, ManualTexture> manual_textures, corner_textures;
std::mutex manual_textures_mutex;

void paint_lower(uint32_t* pixels, int w, int h, int pitch) {
    if (companion_shown) {
        ds_companion.paint(pixels, w, h, pitch);
    } else {
        manual_reading.paint(pixels, w, h, pitch);
    }
}

// The companion's corner button on the lower window's renderer.
void paint_companion_corner(SDL_Renderer* renderer) {
    if (overlay_renderer.panel_of(renderer) != 1) {
        return;
    }
    static auto size = rgds::overlay_sdl<decltype(&SDL_GetRendererOutputSize)>("SDL_GetRendererOutputSize");
    static auto create = rgds::overlay_sdl<decltype(&SDL_CreateTexture)>("SDL_CreateTexture");
    static auto update = rgds::overlay_sdl<decltype(&SDL_UpdateTexture)>("SDL_UpdateTexture");
    static auto copy = rgds::overlay_sdl<decltype(&SDL_RenderCopy)>("SDL_RenderCopy");
    static auto destroy = rgds::overlay_sdl<decltype(&SDL_DestroyTexture)>("SDL_DestroyTexture");
    static auto blend = rgds::overlay_sdl<decltype(&SDL_SetTextureBlendMode)>("SDL_SetTextureBlendMode");
    int w = 0, h = 0;
    if (!size || !create || !update || !copy || !destroy || !blend || size(renderer, &w, &h) != 0 || w < 64 || h < 64) {
        return;
    }
    std::lock_guard<std::mutex> guard(manual_textures_mutex);
    auto& shown = corner_textures[renderer];
    // The button's own part of the panel.
    const int x = (rgds::companion_corner_x - 2) * w / 640, bw = w - x,
              bh = (rgds::companion_corner_y + rgds::companion_corner + 2) * w / 640;
    if (!shown.texture || shown.w != w || shown.h != h) {
        if (shown.texture) {
            destroy(shown.texture);
        }
        shown.w = w;
        shown.h = h;
        shown.texture = create(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, bw, bh);
        if (!shown.texture) {
            return;
        }
        blend(shown.texture, SDL_BLENDMODE_BLEND);
        std::vector<uint32_t> px(size_t(w) * bh);
        rgds::DsCompanion::paint_corner(px.data(), w, bh, w);
        update(shown.texture, nullptr, px.data() + x, w * 4);
    }
    const SDL_Rect where{x, 0, bw, bh};
    copy(renderer, shown.texture, nullptr, &where);
}

void paint_manual(SDL_Renderer* renderer) {
    if (overlay_renderer.panel_of(renderer) != 1) {
        return;
    }
    static auto size = rgds::overlay_sdl<decltype(&SDL_GetRendererOutputSize)>("SDL_GetRendererOutputSize");
    static auto create = rgds::overlay_sdl<decltype(&SDL_CreateTexture)>("SDL_CreateTexture");
    static auto update = rgds::overlay_sdl<decltype(&SDL_UpdateTexture)>("SDL_UpdateTexture");
    static auto copy = rgds::overlay_sdl<decltype(&SDL_RenderCopy)>("SDL_RenderCopy");
    static auto destroy = rgds::overlay_sdl<decltype(&SDL_DestroyTexture)>("SDL_DestroyTexture");
    int w = 0, h = 0;
    if (!size || !create || !update || !copy || !destroy || size(renderer, &w, &h) != 0 || w <= 0 || h <= 0) {
        return;
    }
    std::lock_guard<std::mutex> guard(manual_textures_mutex);
    auto& shown = manual_textures[renderer];
    const bool resized = !shown.texture || shown.w != w || shown.h != h;
    if (resized) {
        if (shown.texture) {
            destroy(shown.texture);
        }
        shown.texture = create(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
        shown.w = w;
        shown.h = h;
        if (!shown.texture) {
            return;
        }
    }
    // Which of the two it is counts too: each has a serial of its own.
    const uint64_t serial = companion_shown ? ds_companion.serial() | 1ull << 63 : manual_reading.serial();
    if (resized || serial != shown.serial) {
        shown.serial = serial;
        shown.px.resize(size_t(w) * h);
        paint_lower(shown.px.data(), w, h, w);
        update(shown.texture, nullptr, shown.px.data(), w * 4);
    }
    copy(renderer, shown.texture, nullptr, nullptr);
}

extern "C" void SDL_RenderPresent(SDL_Renderer* renderer) {
    using Fn = void (*)(SDL_Renderer*);
    initialize();
    static auto next = shared_menu ? rgds::overlay_sdl<Fn>("SDL_RenderPresent")
                                   : reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "SDL_RenderPresent"));
    tick();
    measure_present(renderer);
    if (lower_panel_taken()) {
        paint_manual(renderer);
    } else if (companion_corner_shown) {
        paint_companion_corner(renderer);
    }
    overlay_renderer.capture(renderer);
    overlay_renderer.renderer(renderer, input_blocked());
    overlay_renderer.capture(renderer, true);
    presenting_renderer = true;
    if (next) {
        next(renderer);
    }
    presenting_renderer = false;
}

// DSCore's direct present (its Display::draw_scanout_async, RG DS on a
// scanout tier): no SDL renderer or GL swap is in the frame's path, so the
// engine hands each panel's finished frame here instead, before copying it
// into the buffer it page-flips. The same work as the SDL_RenderPresent hook:
// the presentation telemetry, the launcher's capture, the menu/HUD overlay.
// `display` is the panel's SDL display index (0 the top panel), the pixels
// 0xAARRGGBB rows `pitch` words apart. Runs on the engine's present threads.
extern "C" void rgds_present_canvas(int display, uint32_t* pixels, int w, int h, int pitch) {
    initialize();
    if (!pixels || w <= 0 || h <= 0 || pitch < w) {
        return;
    }
    if (!direct_present.exchange(true) && (live_shader || hd_live)) {
        if (live_shader && engine_screen_filter(live_shader)) {
            live_shader = 0; // DSCore draws it in this present (screen_filter.h)
        } else if (live_shader) {
            std::fprintf(stderr, "RGDS: shader %d needs the renderer; the direct present shows original pixels\n",
                         live_shader.load());
        }
        std::fflush(stderr);
        live_shader = 0;
    }
    tick();
    measure_present(reinterpret_cast<void*>(static_cast<uintptr_t>(display) + 1));
    // Which DS screen this display shows: DSCore's upper window is on display 1 (KMSDRM order).
    const int index = rgds::dscore_screens_swapped() ? (display == 1 ? 1 : 0) : (display == 0 ? 1 : 0);
    if (index == 1 && lower_panel_taken()) {
        paint_lower(pixels, w, h, pitch);
    } else if (index == 1 && companion_corner_shown) {
        rgds::DsCompanion::paint_corner(pixels, w, h, pitch);
    }
    overlay_renderer.capture_canvas(pixels, w, h, pitch, index, false);
    overlay_renderer.canvas(pixels, w, h, pitch, index, input_blocked());
    overlay_renderer.capture_canvas(pixels, w, h, pitch, index, true);
}

extern "C" void SDL_GL_SwapWindow(SDL_Window* window) {
    using Fn = void (*)(SDL_Window*);
    initialize();
    static auto next = shared_menu ? rgds::overlay_sdl<Fn>("SDL_GL_SwapWindow")
                                   : reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "SDL_GL_SwapWindow"));
    tick();
    if (!presenting_renderer) {
        measure_present(window);
        overlay_renderer.capture_gl(window);
        overlay_renderer.gl(window, input_blocked());
    }
    if (next) {
        next(window);
    }
}

void forget_gl(SDL_GLContext context) {
    overlay_renderer.destroy_gl(context);
    game_shader.destroy(context);
    std::lock_guard<std::mutex> guard(textures_mutex);
    for (auto item = renderer_contexts.begin(); item != renderer_contexts.end();) {
        if (item->second == context) {
            item = renderer_contexts.erase(item);
        } else {
            ++item;
        }
    }
}

extern "C" void SDL_GL_DeleteContext(SDL_GLContext context) {
    using Fn = void (*)(SDL_GLContext);
    static auto next = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "SDL_GL_DeleteContext"));
    forget_gl(context);
    {
        std::lock_guard<std::mutex> guard(stats_mutex);
        stats_source = nullptr;
        frame_stats.pause();
    }
    if (next) {
        next(context);
    }
}

extern "C" void SDL_DestroyRenderer(SDL_Renderer* renderer) {
    using Fn = void (*)(SDL_Renderer*);
    static auto next = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "SDL_DestroyRenderer"));
    {
        std::lock_guard<std::mutex> guard(stats_mutex);
        if (stats_source == renderer) {
            stats_source = nullptr;
            frame_stats.pause();
        }
    }
    overlay_renderer.destroy(renderer);
    forget_native_renderer(renderer);
    {
        std::lock_guard<std::mutex> guard(manual_textures_mutex);
        manual_textures.erase(renderer); // its texture goes with the renderer
        corner_textures.erase(renderer);
    }
    SDL_GLContext context = nullptr;
    {
        std::lock_guard<std::mutex> guard(textures_mutex);
        auto found = renderer_contexts.find(renderer);
        if (found != renderer_contexts.end()) {
            context = found->second;
        }
    }
    if (context) {
        forget_gl(context);
    }
    if (next) {
        next(renderer);
    }
}

// DSCore's HD 2D: `rules` (an SDL texture, 256x192) carries the CPU's rules for whatever frame `image` holds, so
// the GPU skips its rules pass; null forgets the pair. Called on the thread that draws, before the draw.
// RG DS Play draws its game texture as it is, with no render target, while a
// screen filter is chosen, so the filter's pass can take that draw.
extern "C" __attribute__((visibility("default"))) int rgds_shader_live() {
    return live_shader.load();
}

// RG DS Play names the texture it draws its game picture from, whatever its size (a
// race with the map moved to the second screen): the filter shades it as a screen of
// that many pixels, so the player no longer has to show the game's whole picture for it.
extern "C" __attribute__((visibility("default"))) void rgds_play_screen(SDL_Texture* texture) {
    std::lock_guard<std::mutex> guard(textures_mutex);
    play_screens.insert(texture);
    native_textures.erase(texture);
}

// The engine's rumble, 0-100, from its own thread: the DS Rumble Pak in DSCore,
// rumble cartridges in RG DS Play. Silent while the in-game menu is up.
extern "C" __attribute__((visibility("default"))) void rgds_rumble(int level) {
    static rgds::Haptics motor;
    int strength = rumble_strength.load(std::memory_order_relaxed);
    if (strength < 0) {
        initialize();
        rumble_strength = strength = saved_rumble_strength();
    }
    motor.set_strength(0);
    motor.set_rumble_strength(blocked_shared.load(std::memory_order_relaxed) ? 0 : strength);
    motor.rumble(std::clamp(level, 0, 100) / 100.f);
}

// An engine's notice, drawn on the lower panel for a few seconds (RetroAchievements in DSCore): kind 0 an unlocked
// achievement with its points, 1 news, 2 a problem. Any thread; the strings are copied.
extern "C" __attribute__((visibility("default"))) void rgds_toast(int kind, const char* title, const char* detail,
                                                                  int points) {
    if (!title || !*title) {
        return;
    }
    overlay_renderer.toast(std::clamp(kind, 0, 2), title, detail ? detail : "", std::max(points, 0));
}

extern "C" __attribute__((visibility("default"))) void rgds_hd_picture(SDL_Texture* image, SDL_Texture* rules) {
    game_shader.pair_rules(image, rules);
}

extern "C" void SDL_DestroyTexture(SDL_Texture* texture) {
    using Fn = void (*)(SDL_Texture*);
    static auto next = rgds::overlay_sdl<Fn>("SDL_DestroyTexture");
    {
        std::lock_guard<std::mutex> guard(textures_mutex);
        native_textures.erase(texture);
        play_screens.erase(texture);
    }
    game_shader.pair_rules(texture, nullptr);
    if (next) {
        next(texture);
    }
}

bool sdl_shader(SDL_Renderer* renderer, SDL_Texture* texture, const SDL_Rect* source, const SDL_Rect* target,
                double angle = 0, const SDL_Point* center = nullptr, SDL_RendererFlip flip = SDL_FLIP_NONE) {
    const bool hd = hd_live;
    if ((!live_shader && !hd) || drawing_shader) {
        return false;
    }
    static auto render_target = rgds::overlay_sdl<decltype(&SDL_GetRenderTarget)>("SDL_GetRenderTarget");
    if (render_target && render_target(renderer)) {
        return false;
    }
    static auto blend = rgds::overlay_sdl<decltype(&SDL_GetTextureBlendMode)>("SDL_GetTextureBlendMode");
    SDL_BlendMode blend_mode = SDL_BLENDMODE_NONE;
    if (blend && blend(texture, &blend_mode) == 0 && blend_mode != SDL_BLENDMODE_NONE &&
        blend_mode != SDL_BLENDMODE_BLEND) {
        return false;
    }
    // Only DS screen textures are shader candidates; menus and RGDS textures
    // keep SDL's own blend/pixel path. Remember dimensions until destruction.
    const bool enhanced = enhanced_game_texture;
    int grid_w = 0, grid_h = 0;
    {
        std::lock_guard<std::mutex> guard(textures_mutex);
        auto found = native_textures.find(texture);
        if (found == native_textures.end()) {
            static auto query = rgds::overlay_sdl<decltype(&SDL_QueryTexture)>("SDL_QueryTexture");
            int width = 0, height = 0;
            if (!query || query(texture, nullptr, nullptr, &width, &height) != 0) {
                return false;
            }
            // RG DS Play's second screen (the companion, the info screen) is the player's own
            // interface, drawn in the launcher's look: like the launcher, it is never filtered.
            // Only its game picture is: 240x160 or 160x144, or whatever size it names
            // (a Super Nintendo race with the map moved off it is 256x99).
            const bool named = play_screens.count(texture) > 0;
            NativeTexture entry{
                renderer,
                rgds::GameShader::screen_texture(width, height) || (enhanced && width == 640 && height == 480) ||
                    (core == "rgds-play" && (named || rgds::GameShader::handheld_texture(width, height))),
                -1};
            if (named) {
                entry.grid_w = width, entry.grid_h = height;
            }
            found = native_textures.emplace(texture, entry).first;
        }
        if (!found->second.game) {
            return false;
        }
        grid_w = found->second.grid_w, grid_h = found->second.grid_h;
    }
    drawing_shader = true;
    bool applied = game_shader.sdl(renderer, texture, live_shader, source, target, angle, center, flip, nullptr,
                                   enhanced, hd, core == "rgds-play", grid_w, grid_h);
    drawing_shader = false;
    static std::atomic<bool> said_declined{false};
    if (hd && !applied && !said_declined.exchange(true)) {
        std::fprintf(stderr, "RGDS: HD 2D pass declined for a game texture; showing it plain\n");
    }
    if (applied) {
        static auto context = rgds::overlay_sdl<decltype(&SDL_GL_GetCurrentContext)>("SDL_GL_GetCurrentContext");
        if (context) {
            std::lock_guard<std::mutex> guard(textures_mutex);
            renderer_contexts[renderer] = context();
        }
    }
    if (on_event_thread()) {
        shader_result(applied);
    } else if (shader_waiting || !applied) {
        shader_outcome = applied ? 1 : 2;
    }
    return applied;
}

using CopyTexture = int (*)(SDL_Renderer*, SDL_Texture*, const SDL_Rect*, const SDL_Rect*);

extern "C" int SDL_RenderCopy(SDL_Renderer* renderer, SDL_Texture* texture, const SDL_Rect* source,
                              const SDL_Rect* target) {
    initialize();
    using Fn = CopyTexture;
    static auto copy = rgds::overlay_sdl<Fn>("SDL_RenderCopy");
    if (shared_menu) {
        if (sdl_shader(renderer, texture, source, target)) {
            return 0;
        }
        return copy ? copy(renderer, texture, source, target) : -1;
    }
    static auto next = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "SDL_RenderCopy"));
    return next ? next(renderer, texture, source, target) : -1;
}

extern "C" int SDL_RenderCopyEx(SDL_Renderer* renderer, SDL_Texture* texture, const SDL_Rect* source,
                                const SDL_Rect* target, double angle, const SDL_Point* center, SDL_RendererFlip flip) {
    initialize();
    using Fn = int (*)(SDL_Renderer*, SDL_Texture*, const SDL_Rect*, const SDL_Rect*, double, const SDL_Point*,
                       SDL_RendererFlip);
    static auto copy = rgds::overlay_sdl<Fn>("SDL_RenderCopyEx");
    if (shared_menu) {
        if (sdl_shader(renderer, texture, source, target, angle, center, flip)) {
            return 0;
        }
        return copy ? copy(renderer, texture, source, target, angle, center, flip) : -1;
    }
    static auto next = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "SDL_RenderCopyEx"));
    return next ? next(renderer, texture, source, target, angle, center, flip) : -1;
}

// Weston on RG DS does not reliably deliver the Goodix panel to engine
// windows. Use the same calibrated, non-grabbing reader as the launcher.
// Window 0 deliberately selects DSperate's lower panel, including screen swaps.
rgds::TouchDevice ds_touch;
bool ds_touch_started = false, ds_touch_down = false, ds_touch_suppressed = false;
void manual_touch(int kind, int x, int y);
bool set_engine_reading(int mode);
void hand_over_touch();

void route_ds_touch(const std::vector<rgds::TouchPoint>& points, bool blocked) {
    auto emit = [](const rgds::TouchPoint& point) {
        SDL_Event event{};
        event.type = point.kind == 0 ? SDL_FINGERDOWN : point.kind == 1 ? SDL_FINGERMOTION : SDL_FINGERUP;
        event.tfinger.touchId = -2;
        event.tfinger.fingerId = 1;
        event.tfinger.windowID = 0;
        event.tfinger.x = float(point.x) / 640;
        event.tfinger.y = float(point.y) / 480;
        event.tfinger.pressure = point.kind < 2 ? 1 : 0;
        events.push_back(event);
    };
    if (blocked && ds_touch_down) {
        emit({2, 0, 0});
        ds_touch_down = false;
        ds_touch_suppressed = true;
    }
    for (const auto& point : points) {
        if (blocked || ds_touch_suppressed) {
            ds_touch_suppressed = point.kind < 2;
            continue;
        }
        if (point.kind < 2 || ds_touch_down) {
            emit(point);
        }
        ds_touch_down = point.kind < 2;
    }
}

// Which game this is, once the engine has it: the companion is for some games only. The marker beside the control file
// tells the game menu to offer it.
void look_for_companion() {
    if (companion_known || core != "dsperate") {
        return;
    }
    static auto read =
        reinterpret_cast<int (*)(unsigned, unsigned char*, unsigned)>(dlsym(RTLD_DEFAULT, "rgds_read_cartridge"));
    unsigned char code[4];
    if (!read) {
        companion_known = true; // an engine without it
        return;
    }
    if (read(0x0C, code, 4) != 4) {
        return; // no game yet
    }
    companion_known = true;
    companion_supported = rgds::DsCompanion::supports(std::string(code, code + 4));
    if (!companion_supported) {
        return;
    }
    const std::string settings = env("RGDS_MANUAL_SETTINGS"); // the player's folder
    ds_companion.load({env("RGDS_MANUAL_FONTS"), env("RGDS_MANUAL_PREFERENCES"),
                       settings.empty() ? "" : settings.substr(0, settings.rfind('/') + 1) + "ds-companion.ini"});
    companion_corner_shown = ds_companion.corner();
    if (!control.empty()) {
        write_file_atomic_bytes(control + ".companion", "ready\n");
    }
}

// Takes the touches that began on the corner button out of the game's; a tap there opens the companion.
std::vector<rgds::TouchPoint> companion_corner_touch(std::vector<rgds::TouchPoint> points) {
    std::vector<rgds::TouchPoint> rest;
    for (const auto& point : points) {
        if (point.kind == 0) {
            companion_corner_down = rgds::on_companion_corner(point.x, point.y);
        }
        if (!companion_corner_down) {
            rest.push_back(point);
            continue;
        }
        if (point.kind >= 2) {
            companion_corner_down = false;
            if (point.kind == 2 && rgds::on_companion_corner(point.x, point.y) && open_companion()) {
                return {};
            }
        }
    }
    return rest;
}

void poll_ds_touch() {
    // RG DS Play takes the lower panel's touches for its second screen (dock, boards).
    if (core != "dsperate" && core != "rgds-play") {
        return;
    }
    if (!ds_touch_started) {
        ds_touch_started = true;
        auto path = std::getenv("RGDS_TOUCH_DEV");
        ds_touch.open_device(path ? path : "");
    }
    bool blocked = input_blocked();
    auto points = ds_touch.poll();
    look_for_companion();
    if (!lower_panel_taken()) {
        if (companion_corner_shown && !blocked) {
            points = companion_corner_touch(std::move(points));
            if (companion_shown) {
                return;
            }
        }
        route_ds_touch(points, blocked);
        return;
    }
    if (blocked) {
        return; // the game menu's
    }
    for (const auto& point : points) {
        manual_touch(point.kind, point.x, point.y);
        if (!lower_panel_taken()) {
            return; // closed: what is left of this touch is nobody's
        }
    }
    if (companion_shown) {
        manual_touch(-1, 0, 0); // what an earlier tap asked for
        return;
    }
    std::vector<std::pair<int, int>> down;
    for (const auto& finger : ds_touch.fingers()) {
        down.emplace_back(finger.x, finger.y);
    }
    manual_reading.fingers(down);
}

// Without a panel of its own to read (a desktop), the mouse or a finger on the lower window is the reader's.
bool manual_event(const SDL_Event& event) {
    static auto find = rgds::overlay_sdl<decltype(&SDL_GetWindowFromID)>("SDL_GetWindowFromID");
    static auto title = rgds::overlay_sdl<decltype(&SDL_GetWindowTitle)>("SDL_GetWindowTitle");
    static auto size = rgds::overlay_sdl<decltype(&SDL_GetWindowSize)>("SDL_GetWindowSize");
    Uint32 id = 0;
    int kind = 0;
    float x = 0, y = 0;
    const bool finger = event.type >= SDL_FINGERDOWN && event.type <= SDL_FINGERMOTION;
    if (event.type == SDL_MOUSEBUTTONDOWN || event.type == SDL_MOUSEBUTTONUP) {
        id = event.button.windowID;
        kind = event.type == SDL_MOUSEBUTTONDOWN ? 0 : 2;
        x = float(event.button.x);
        y = float(event.button.y);
    } else if (event.type == SDL_MOUSEMOTION) {
        id = event.motion.windowID;
        kind = 1;
        x = float(event.motion.x);
        y = float(event.motion.y);
    } else if (finger) {
        id = event.tfinger.windowID;
        kind = event.type == SDL_FINGERDOWN ? 0 : event.type == SDL_FINGERMOTION ? 1 : 2;
    } else {
        return false;
    }
    auto* window = find ? find(id) : nullptr;
    const char* name = window && title ? title(window) : nullptr;
    if (!name || !std::strstr(name, "Bottom") || !size) {
        return false;
    }
    int w = 0, h = 0;
    size(window, &w, &h);
    if (w <= 0 || h <= 0) {
        return true;
    }
    // A touch's mouse copy is swallowed: the finger events carry it.
    if (!finger && (event.type == SDL_MOUSEMOTION ? event.motion.which : event.button.which) == SDL_TOUCH_MOUSEID) {
        return true;
    }
    if (event.type == SDL_MOUSEMOTION && !(event.motion.state & SDL_BUTTON_LMASK)) {
        return true;
    }
    if (finger) {
        x = event.tfinger.x * w, y = event.tfinger.y * h;
    }
    manual_touch(kind, std::clamp(int(x * 640 / w), 0, 639), std::clamp(int(y * 480 / h), 0, 479));
    return true;
}

// The engine's layout for the reader: 0 as it was, 1 both screens on the upper panel, 2 the same with the game held.
bool set_engine_reading(int mode) {
    auto apply = reinterpret_cast<int (*)(int)>(dlsym(RTLD_DEFAULT, "rgds_set_reading"));
    return apply && apply(mode);
}

// The lower panel changes hands: a finger down now was meant for what it showed before.
void hand_over_touch() {
    route_ds_touch({}, true);
    ds_touch.discard_until_release();
    ds_touch_suppressed = false;
}

void manual_touch(int kind, int x, int y) {
    if (companion_shown) {
        switch (ds_companion.touch(kind, x, y)) {
        case rgds::CompanionRequest::Close:
            close_companion();
            break;
        case rgds::CompanionRequest::Layout:
            ds_companion.toggle_layout();
            set_engine_reading(ds_companion.mode());
            break;
        case rgds::CompanionRequest::None:
            break;
        }
        return;
    }
    switch (manual_reading.touch(kind, x, y)) {
    case rgds::ManualRequest::Close:
        close_manual();
        break;
    case rgds::ManualRequest::Pause:
        manual_reading.toggle_pause();
        set_engine_reading(manual_reading.pause() ? 2 : 1);
        break;
    case rgds::ManualRequest::None:
        break;
    }
}

namespace {
void release_touch_after_resume() {
    if (core != "dsperate" && core != "rgds-play") {
        return;
    }
    route_ds_touch({}, true);
    ds_touch.discard_until_release();
    ds_touch_suppressed = false;
}

bool open_manual() {
    if (core != "dsperate") {
        return false;
    }
    if (manual_shown) {
        return true;
    }
    close_companion();
    const rgds::ManualFiles files{env("RGDS_MANUAL_ROM"), env("RGDS_MANUAL_ART"), env("RGDS_MANUAL_FONTS"),
                                  env("RGDS_MANUAL_PREFERENCES"), env("RGDS_MANUAL_SETTINGS")};
    if (files.rom.empty() || !manual_reading.open(files)) {
        return false;
    }
    if (!set_engine_reading(manual_reading.pause() ? 2 : 1)) {
        manual_reading.close();
        return false;
    }
    hand_over_touch();
    manual_shown = true;
    if (!control.empty()) {
        write_file_atomic_bytes(control + ".manual", "open\n"); // the game menu offers the way back
    }
    return true;
}

void close_manual() {
    if (!manual_shown) {
        return;
    }
    manual_shown = false;
    set_engine_reading(0);
    manual_reading.close();
    hand_over_touch();
    if (!control.empty()) {
        unlink((control + ".manual").c_str());
    }
}
}

// The same for the companion.
namespace {
bool open_companion() {
    look_for_companion();
    if (!companion_supported) {
        return false;
    }
    if (companion_shown) {
        return true;
    }
    close_manual();
    using Read = int (*)(unsigned, unsigned char*, unsigned);
    const rgds::GameReads reads{reinterpret_cast<Read>(dlsym(RTLD_DEFAULT, "rgds_read_memory")),
                                reinterpret_cast<Read>(dlsym(RTLD_DEFAULT, "rgds_read_cartridge"))};
    if (!ds_companion.open(reads)) {
        return false;
    }
    if (!set_engine_reading(ds_companion.mode())) {
        ds_companion.close();
        return false;
    }
    hand_over_touch();
    companion_shown = true;
    if (!control.empty()) {
        write_file_atomic_bytes(control + ".companion", "open\n");
    }
    return true;
}

void close_companion() {
    if (!companion_shown) {
        return;
    }
    companion_shown = false;
    set_engine_reading(0);
    ds_companion.close();
    companion_corner_shown = ds_companion.corner();
    companion_corner_down = false;
    hand_over_touch();
    if (!control.empty()) {
        write_file_atomic_bytes(control + ".companion", "ready\n");
    }
}
}

extern "C" int SDL_PollEvent(SDL_Event* event) {
    using Fn = int (*)(SDL_Event*);
    initialize();
    static auto next = reinterpret_cast<Fn>(input_symbol("SDL_PollEvent"));
    if (event_thread.load(std::memory_order_relaxed) == std::thread::id{}) {
        event_thread = std::this_thread::get_id();
    }
    tick(true);
    poll_ds_touch();
    if (event && !events.empty()) {
        *event = events.front();
        events.pop_front();
        remember_control_event(*event);
        latency_trace.event(*event);
        return 1;
    }
    auto native = [&]() {
        NativeInputGuard guard(reading_native_event);
        return next ? next(event) : 0;
    };
    int result = native();
    while (result && event && shared_menu) {
        if (!normalize_joystick_event(*event)) {
            result = native();
            continue;
        }
        if (lower_panel_taken() && !ds_touch.available() && !input_blocked() && manual_event(*event)) {
            result = native();
            continue;
        }
        if ((ds_touch.available() && ((event->type >= SDL_FINGERDOWN && event->type <= SDL_FINGERMOTION) ||
                                      ((event->type == SDL_MOUSEBUTTONDOWN || event->type == SDL_MOUSEBUTTONUP) &&
                                       event->button.which == SDL_TOUCH_MOUSEID) ||
                                      (event->type == SDL_MOUSEMOTION && event->motion.which == SDL_TOUCH_MOUSEID))) ||
            menu_event(*event) || (input_blocked() && game_input(*event)) || defer_start(*event) ||
            !remap_event(*event)) {
            result = native();
            continue;
        }
        break;
    }
    if (!result && event && !events.empty()) {
        *event = events.front();
        events.pop_front();
        remember_control_event(*event);
        latency_trace.event(*event);
        return 1;
    }
    if (result && event && autosave && event->type == SDL_QUIT && !quit_at) {
        request_quit();
        return 0;
    }
    if (result && event) {
        remember_control_event(*event);
        // SDL_PollEvent(NULL) only asks whether anything waits, and with no result `event` holds nothing new.
        latency_trace.event(*event);
    }
    return result;
}

extern "C" Uint8 SDL_JoystickGetButton(SDL_Joystick* stick, int button) {
    using Fn = Uint8 (*)(SDL_Joystick*, int);
    initialize();
    static auto next = reinterpret_cast<Fn>(input_symbol("SDL_JoystickGetButton"));
    if (reading_native_buttons) {
        return next ? next(stick, button) : 0;
    }
    tick();
    if (shared_menu && button == 8) {
        return 0;
    }
    int logical = rgds::joystick_source(button);
    auto value = input_blocked() ? 0
                 : shared_menu && logical >= 0 && logical < 12
                     ? Uint8(joystick_source_down(stick, control_mapping.source_for(logical)))
                 : next ? next(stick, button)
                        : 0;
    if (shared_menu && !input_blocked() && mainline_joystick(stick) && !(logical >= 0 && logical < 12)) {
        int raw = mainline_index(stick, rgds::MainlineControls::raw_button(logical));
        value = next && raw >= 0 ? next(stick, raw) : 0;
    }
    if (shared_menu && logical >= 12 && control_mapping.used(logical)) {
        value = 0;
    }
    return value;
}

extern "C" Uint8 SDL_GameControllerGetButton(SDL_GameController* pad, SDL_GameControllerButton button) {
    using Fn = Uint8 (*)(SDL_GameController*, SDL_GameControllerButton);
    initialize();
    static auto next = reinterpret_cast<Fn>(input_symbol("SDL_GameControllerGetButton"));
    if (reading_native_buttons) {
        return next ? next(pad, button) : 0;
    }
    tick();
    if ((shared_menu && button == SDL_CONTROLLER_BUTTON_GUIDE) || input_blocked()) {
        return 0;
    }
    int logical = controller_source(button);
    if (shared_menu && logical >= 0 && logical < 12) {
        return Uint8(controller_source_down(pad, control_mapping.source_for(logical)));
    }
    if (shared_menu && logical >= 12 && control_mapping.used(logical)) {
        return 0;
    }
    return next ? next(pad, button) : 0;
}

extern "C" const Uint8* SDL_GetKeyboardState(int* count) {
    using Fn = const Uint8* (*)(int*);
    initialize();
    static auto next = reinterpret_cast<Fn>(input_symbol("SDL_GetKeyboardState"));
    int length = 0;
    auto source = next ? next(&length) : nullptr;
    if (count) {
        *count = length;
    }
    initialize();
    if (!source || !shared_menu) {
        return source;
    }
    bool blocked = input_blocked(), active_pulse = now() - pulse_at < 160 && (pulse == 1 || pulse == 2),
         menu_key = false;
    for (auto key : {SDL_SCANCODE_AC_HOME, SDL_SCANCODE_HOME, SDL_SCANCODE_AC_BACK, SDL_SCANCODE_MENU}) {
        if (key < length && source[key]) {
            menu_key = true;
        }
    }
    if (!blocked && !active_pulse && !menu_key) {
        return source;
    }
    RGDS_PROFILE(keyboard_copies, 1);
    static thread_local std::vector<Uint8> keys;
    keys.assign(source, source + length);
    if (blocked) {
        std::fill(keys.begin(), keys.end(), 0);
    }
    for (auto key : {SDL_SCANCODE_AC_HOME, SDL_SCANCODE_HOME, SDL_SCANCODE_AC_BACK, SDL_SCANCODE_MENU}) {
        if (key < length) {
            keys[key] = 0;
        }
    }
    if (active_pulse) {
        auto key = pulse == 1 ? SDL_SCANCODE_F5 : SDL_SCANCODE_F7;
        if (key < length) {
            keys[key] = 1;
        }
    }
    return keys.data();
}

extern "C" int SDL_PeepEvents(SDL_Event* output, int count, SDL_eventaction action, Uint32 low, Uint32 high) {
    using Fn = int (*)(SDL_Event*, int, SDL_eventaction, Uint32, Uint32);
    initialize();
    static auto next = reinterpret_cast<Fn>(input_symbol("SDL_PeepEvents"));
    if (reading_native_event || !shared_menu || !output || action != SDL_GETEVENT || count <= 0) {
        return next ? next(output, count, action, low, high) : 0;
    }
    tick();
    int kept = 0;
    auto drain = [&]() {
        for (auto item = events.begin(); item != events.end() && kept < count;) {
            if (item->type >= low && item->type <= high) {
                output[kept++] = *item;
                item = events.erase(item);
            } else {
                ++item;
            }
        }
    };
    drain();
    int result = 0;
    {
        NativeInputGuard guard(reading_native_event);
        if (next && kept < count) {
            result = next(output + kept, count - kept, action, low, high);
        }
    }
    if (result < 0) {
        return kept ? kept : result;
    }
    int begin = kept;
    for (int i = 0; i < result; i++) {
        auto event = output[begin + i];
        if (normalize_joystick_event(event) && !menu_event(event) && !(input_blocked() && game_input(event)) &&
            !defer_start(event) && remap_event(event)) {
            output[kept++] = event;
        }
    }
    drain();
    for (int i = 0; i < kept; i++) {
        remember_control_event(output[i]);
    }
    return kept;
}

extern "C" Uint32 SDL_GetMouseState(int* x, int* y) {
    using Fn = Uint32 (*)(int*, int*);
    initialize();
    static auto next = reinterpret_cast<Fn>(input_symbol("SDL_GetMouseState"));
    auto result = next ? next(x, y) : 0;
    return input_blocked() ? 0 : result;
}

extern "C" Sint16 SDL_JoystickGetAxis(SDL_Joystick* stick, int axis) {
    using Fn = Sint16 (*)(SDL_Joystick*, int);
    initialize();
    static auto next = reinterpret_cast<Fn>(input_symbol("SDL_JoystickGetAxis"));
    return input_blocked() ? 0 : next ? next(stick, axis) : 0;
}

extern "C" Sint16 SDL_GameControllerGetAxis(SDL_GameController* pad, SDL_GameControllerAxis axis) {
    using Fn = Sint16 (*)(SDL_GameController*, SDL_GameControllerAxis);
    initialize();
    static auto next = reinterpret_cast<Fn>(input_symbol("SDL_GameControllerGetAxis"));
    if (reading_native_buttons) {
        return next ? next(pad, axis) : 0;
    }
    if (input_blocked() || (shared_menu && ((axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT && control_mapping.used(12)) ||
                                            (axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT && control_mapping.used(13))))) {
        return 0;
    }
    return next ? next(pad, axis) : 0;
}

extern "C" Uint8 SDL_JoystickGetHat(SDL_Joystick* stick, int hat) {
    using Fn = Uint8 (*)(SDL_Joystick*, int);
    initialize();
    static auto next = reinterpret_cast<Fn>(input_symbol("SDL_JoystickGetHat"));
    if (reading_native_buttons) {
        return next ? next(stick, hat) : 0;
    }
    if (input_blocked()) {
        return 0;
    }
    if (!shared_menu || hat != 0) {
        return next ? next(stick, hat) : 0;
    }
    Uint8 value = 0;
    for (int logical = 8; logical < 12; logical++) {
        if (joystick_source_down(stick, control_mapping.source_for(logical))) {
            value |= rgds::hat_bit(logical);
        }
    }
    return value;
}
#ifdef __linux__
bool anbernic_input(int descriptor) {
    using Fn = int (*)(int, unsigned long, ...);
    static auto next = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "ioctl"));
    char name[128]{};
    // ROCKNIX's joypad is a mainline pad: BTN_TL2 (312) is its L2 and BTN_MODE (316) its F key.
    return next && next(descriptor, EVIOCGNAME(sizeof(name)), name) >= 0 &&
           (std::strstr(name, "ANBERNIC") || (std::strstr(name, "retrogame_joypad") && !rocknix_joypad(name)));
}

extern "C" int ioctl(int descriptor, unsigned long request, ...) noexcept {
    using Fn = int (*)(int, unsigned long, ...);
    static auto next = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "ioctl"));
    va_list arguments;
    va_start(arguments, request);
    void* value = va_arg(arguments, void*);
    va_end(arguments);
    // Only evdev requests matter here. A GPU-drawing game makes a thousand DRM calls a second through this hook
    // (Crazy Taxi on Flycast: 950), and each one searched the environment for RGDS_SHARED_MENU.
    if (_IOC_TYPE(request) != 'E') {
        return next ? next(descriptor, request, value) : -1;
    }
    // The shared menu and volume watcher need independent evdev clients.
    // Engines otherwise grab touch/keys exclusively.
    if (request == EVIOCGRAB && value && env("RGDS_SHARED_MENU") == "1") {
        return 0;
    }
    int result = next ? next(descriptor, request, value) : -1;
    if (result >= 0 && value && std::getenv("RGDS_SHARED_MENU") && _IOC_TYPE(request) == 'E' &&
        _IOC_NR(request) == 0x18) {
        auto bits = static_cast<unsigned char*>(value);
        auto size = _IOC_SIZE(request);
        if (initialized && input_blocked()) {
            std::memset(bits, 0, size);
            return result;
        }
        bool anbernic = anbernic_input(descriptor);
        // Consume physical Menu before remapping: legacy output code 312 can
        // also represent a legitimate mapped input on a mainline device.
        for (int code : {102, 139, 158, 172, 312, 316, 354}) {
            if (rgds::game_menu_code(code, anbernic) && static_cast<unsigned>(code / 8) < size) {
                bits[code / 8] &= static_cast<unsigned char>(~(1 << (code % 8)));
            }
        }
        // BTN_TL2 (312) is a real trigger on standard/mainline pads.
    }
    return result;
}

extern "C" ssize_t read(int descriptor, void* buffer, size_t size) {
    using Fn = ssize_t (*)(int, void*, size_t);
    static auto next = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "read"));
    static const bool shared = std::getenv("RGDS_SHARED_MENU") != nullptr; // set by the launcher, never in flight
    if (!shared) {
        return next ? next(descriptor, buffer, size) : -1;
    }
    // An evdev node is a character device, major 13, minor 64 and up (below: js, mouse, mice). fstat instead of
    // reading the descriptor's path back from /proc on every read of anything (2% of Flycast's drawing thread).
    struct stat node{};
    bool input = fstat(descriptor, &node) == 0 && S_ISCHR(node.st_mode) && major(node.st_rdev) == 13 &&
                 minor(node.st_rdev) >= 64;
    // Every evdev client reads libc directly; touch framing and calibration
    // stay native.
    Fn reader = next;
    if (input) {
        static void* libc = dlopen("libc.so.6", RTLD_NOW | RTLD_LOCAL);
        static auto raw = libc ? reinterpret_cast<Fn>(dlsym(libc, "read")) : nullptr;
        if (raw) {
            reader = raw;
        }
    }
    auto result = reader ? reader(descriptor, buffer, size) : -1;
    if (result <= 0 || !input || result % sizeof(input_event)) {
        return result;
    }
    initialize();
    if (!shared_menu) {
        return result;
    }
    auto events = static_cast<input_event*>(buffer);
    bool blocked = input_blocked(), anbernic = anbernic_input(descriptor);
    for (ssize_t i = 0; i < result / ssize_t(sizeof(input_event)); i++) {
        auto& event = events[i];

        struct Packet {
            uint64_t micros;
            int type, code, value;
        };

        Packet packet{uint64_t(event.time.tv_sec) * 1000000 + uint64_t(event.time.tv_usec), event.type, event.code,
                      event.value};
        double stamp = double(packet.micros) / 1000000.0;
        bool fresh = stamp <= 0 || stamp >= (stamp > 1000000000 ? resume_realtime : resume_monotonic);
        if (fresh && packet.type == 1 && packet.value >= 0 && packet.value <= 1) {
            int source = rgds::game_menu_code(packet.code, anbernic) ? rgds::control_menu
                         : packet.code == (anbernic ? 311 : 315)     ? rgds::control_start
                                                                     : -1;
            if (source == rgds::control_menu && !rgds::game_switcher_code(packet.code, anbernic)) {
                if (packet.value == 1) {
                    request_game_menu();
                }
            } else if (source >= 0) {
                observe_shortcut(source, packet.value == 1);
            }
        }
        rgds::filter_game_input(packet, blocked, anbernic, resume_monotonic, resume_realtime);
        event.type = Uint16(packet.type);
        event.code = Uint16(packet.code);
        event.value = packet.value;
    }
    return result;
}
#endif
extern "C" int kill(pid_t pid, int signal) {
    using Fn = int (*)(pid_t, int);
    static auto next = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "kill"));
    initialize();
    if (pid == getpid() && signal == SIGTERM && !core.empty() && autosave && !quit_at) {
        request_quit();
        return 0;
    }
    return next ? next(pid, signal) : -1;
}
