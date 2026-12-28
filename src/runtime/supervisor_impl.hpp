#pragma once
// runtime/game_menu.py in C++: MenuInput (the menu keys, the Menu + R screenshot chord, the fast-forward button) and
// GameMenu (the pause menu's helper process, the control-file protocol with the engine and the bridge, checkpoints,
// slots, the switcher, restarts, screenshots, lid/power-key/idle sleep and dimming). Same files, tokens, messages,
// deadlines and signals as the Python, which the tests in tests/rgds_run_supervisor_test.cpp hold it to.
//
// The runner drives it as an event loop (launch.hpp):
//
//     GameMenu menu(child, app, data, core, rom, env, std::move(inputs), park);
//     while (!child.poll() && !menu.parked) {
//         menu.poll();
//         ...playtime checkpoints...
//         wait_for(menu.wake_fds(), menu.wait_hint_ms());   // poll(2) on the fds, at most that long
//     }
//
// Python slept 20 ms between polls; wait_hint_ms() keeps that cadence (the bridge's trigger files, the menu's request
// file and the engine's result file are polled), and wake_fds() lets a key press through at once.
#ifdef __linux__
#include <sys/inotify.h>
#endif
#include "../platform/ctr_content.hpp"
#include "memory_guard.hpp"
#include "supervisor_audio.hpp"
#include "supervisor_hw.hpp"
#include "supervisor_play.hpp"
#include "supervisor_util.hpp"
#include "supervisor_vault.hpp"

namespace rgds::run {

// written by usr/libexec/rgds/power when a sleep ends only to power off (the launcher acts on it too)
inline fs::path& POWEROFF_REQUEST() {
    static fs::path path = "/run/rgds/poweroff-requested";
    return path;
}

inline constexpr const char* LOW_MEMORY_MESSAGE = "Memory is low. Save in the game now.";
inline const std::string SAVE_NET_MESSAGE =
    "Save states are off while local wireless is on. The game's own saves still work.";

// game_menu.menu_button_action: the logo/Guide button and the separate Home key have distinct routes.
inline std::optional<std::string> menu_button_action(int code, bool anbernic = false) {
    if (anbernic ? (code == 312 || code == 354) : code == 316) {
        return std::string("menu");
    }
    if (code == 102 || code == 139 || code == 158 || code == 172) {
        return std::string("game-menu");
    }
    return std::nullopt;
}

// game_menu.menu_environment: a unique touch node, found once. The discovery is replaceable for tests.
inline std::function<sup::TouchChoice()>& touch_discovery() {
    static std::function<sup::TouchChoice()> discover = [] {
        return sup::discover_touch();
    };
    return discover;
}

inline Env menu_environment(const Env& environment) {
    Env result = environment;
    if (!env_get(result, "RGDS_TOUCH_DEV").empty()) {
        return result;
    }
    sup::TouchChoice inputs;
    try {
        inputs = touch_discovery()();
    } catch (const std::exception&) {
        return result;
    }
    if (inputs.touch && !inputs.ambiguous) {
        result["RGDS_TOUCH_DEV"] = *inputs.touch;
    }
    return result;
}

inline bool stop_outside_mixer(Child& child) {
    sup::ChildRef ref(child);
    return sup::stop_outside_mixer(ref);
}

class VolumeWatch : public sup::VolumeWatch {
public:
    using sup::VolumeWatch::VolumeWatch;
};

// game_menu.MenuInput
class MenuInput {
public:
    std::vector<int> descriptors;
    std::map<int, std::vector<int>> codes;
    std::map<int, int> starts;
    std::map<int, bool> calibrated, mainline;
    std::optional<fs::path> data, rom;
    sup::Dict profile;
    sup::Shortcut shortcut;
    double profile_at = 0;
    bool r_held = false, chorded = false;
    double chord_at = -10, chord_released = -10;
    std::optional<std::string> profile_stamp;
    std::set<std::tuple<int, int, int>> suppressed_keys;
    sup::FastForwardButton speed;
    std::string system;
    bool speed_chord = false;
    sup::StateButtons states;
    std::deque<std::string> actions;

public:
    // No key held and nothing timed pending (a chord, a hold, a queued action): the runner may sleep longer, and a
    // key event wakes it through fds() anyway.
    bool quiet(double now) const {
        return !r_held && !chorded && actions.empty() && !shortcut.start && !shortcut.menu && !shortcut.pending &&
               speed.held.empty() && states.loading.empty() && now - chord_at > 1 && now - chord_released > 1;
    }

    static constexpr int MENU_CODES[] = {102, 139, 158, 172, 316};
    static constexpr int ANBERNIC_MENU_CODES[] = {102, 139, 158, 172, 312, 354};

    MenuInput(const std::optional<fs::path>& data_ = std::nullopt, const std::optional<fs::path>& rom_ = std::nullopt,
              bool scan = true)
        : data(data_), rom(rom_) {
        if (data) {
            profile = sup::load_control_profile(*data, rom);
        } else {
            profile.set("shortcut", "start+menu");
            profile.set("shortcut_action", "home");
        }
        shortcut = sup::Shortcut(profile.get("shortcut"), profile.get("shortcut_action"));
        speed.configure(profile);
        states.configure(profile);
        if (rom) {
            system = sup::system_of(*rom);
        }
        speed_chord = sup::fast_forward_chorded(profile, system);
        if (scan) {
            scan_devices();
        }
    }

    virtual ~MenuInput() { close(); }

    MenuInput(const MenuInput&) = delete;
    MenuInput& operator=(const MenuInput&) = delete;

    void scan_devices(const fs::path& directory = "/dev/input") {
        for (auto& path : sup::event_nodes(directory)) {
            int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) {
                continue;
            }
            unsigned char bits[96] = {};
            char name[128] = {};
            if (!sup::ioctl_bytes(fd, sup::EVIOCGBIT_KEY_96, bits) ||
                !sup::ioctl_bytes(fd, sup::EVIOCGNAME_128, name)) {
                ::close(fd);
                continue;
            }
            std::string n(name, strnlen(name, sizeof name));
            bool rocknix = n == "retrogame_joypad" && independent();
            bool cal = n.find("ANBERNIC") != std::string::npos ||
                       (n.find("retrogame_joypad") != std::string::npos && !rocknix);
            bool any = false;
            for (int code : cal ? std::vector<int>(std::begin(ANBERNIC_MENU_CODES), std::end(ANBERNIC_MENU_CODES))
                                : std::vector<int>(std::begin(MENU_CODES), std::end(MENU_CODES))) {
                any = any || sup::bit_set(bits, code);
            }
            if (!any) {
                ::close(fd);
                continue;
            }
            bool gpio = n.find("gpio-keys-control") != std::string::npos;
            add_device(fd, cal, cal || gpio || rocknix, gpio || rocknix);
        }
    }

    // One device's menu keys: Anbernic numbering when calibrated_codes (the stock driver), mainline otherwise.
    void add_device(int fd, bool anbernic_codes, bool calibrated_, bool mainline_) {
        descriptors.push_back(fd);
        codes[fd] = anbernic_codes ? std::vector<int>(std::begin(ANBERNIC_MENU_CODES), std::end(ANBERNIC_MENU_CODES))
                                   : std::vector<int>(std::begin(MENU_CODES), std::end(MENU_CODES));
        starts[fd] = anbernic_codes ? 311 : 315;
        calibrated[fd] = calibrated_;
        mainline[fd] = mainline_;
    }

    bool has_descriptors() const { return !descriptors.empty(); }

    virtual std::vector<int> fds() const { return descriptors; }

    void push(const std::optional<std::string>& change) {
        if (change) {
            actions.push_back(*change);
        }
    }

    std::string profile_stamps() const {
        auto [global, local] = sup::control_paths(*data, rom);
        std::string out;
        for (auto path : {std::optional<fs::path>(global), local}) {
            struct stat st{};
            if (path && ::stat(path->c_str(), &st) == 0) {
#ifdef __APPLE__
                long long m = (long long)st.st_mtimespec.tv_sec * 1000000000LL + st.st_mtimespec.tv_nsec;
                long long c = (long long)st.st_ctimespec.tv_sec * 1000000000LL + st.st_ctimespec.tv_nsec;
#else
                long long m = (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
                long long c = (long long)st.st_ctim.tv_sec * 1000000000LL + st.st_ctim.tv_nsec;
#endif
                out += std::to_string(st.st_ino) + "," + std::to_string(st.st_size) + "," + std::to_string(m) + "," +
                       std::to_string(c) + ";";
            } else {
                out += "none;";
            }
        }
        return out;
    }

    // The next action ("home", "menu", "game-menu", "screenshot", "fast-forward-*"), or nullopt.
    virtual std::optional<std::string> poll() {
        double now = sup::now();
        if (data && now - profile_at >= .25) {
            profile_at = now;
            std::string stamps;
            try {
                stamps = profile_stamps();
            } catch (const ProfileError&) {
                stamps = "unreadable";
            }
            if (stamps != profile_stamp) {
                profile_stamp = stamps;
                auto p = sup::load_control_profile(*data, rom);
                shortcut.mode = p.get("shortcut");
                shortcut.action = p.get("shortcut_action");
                profile = p;
                push(speed.configure(p));
                speed_chord = sup::fast_forward_chorded(p, system);
                states.configure(p);
            }
        }
        for (int fd : sup::readable(descriptors)) {
            auto data_read = sup::read_some(fd, sup::EVENT_SIZE * 64);
            if (!data_read) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    continue;
                }
                push(speed.feed(speed.source, false, fd));
                states.release(fd);
                descriptors.erase(std::remove(descriptors.begin(), descriptors.end(), fd), descriptors.end());
                ::close(fd);
                continue;
            }
            for (auto& e : sup::events(*data_read)) {
                auto held = std::make_tuple(fd, int(e.type), int(e.code));
                if (suppressed_keys.count(held)) {
                    if (e.value == 0) {
                        suppressed_keys.erase(held);
                    }
                    continue;
                }
                if (e.type == 0 && e.code == 3) {
                    push(speed.feed(speed.source, false, fd));
                    states.release(fd);
                }
                bool cal = calibrated.count(fd) && calibrated[fd];
                bool main = mainline.count(fd) && mainline[fd];
                if ((e.value == 0 || e.value == 1 || e.value == -1) && (e.type == 1 || e.type == 3) && cal) {
                    if (e.type == 3 && (e.code == 16 || e.code == 17)) {
                        for (auto source : e.code == 16 ? std::vector<std::string>{"left", "right"}
                                                        : std::vector<std::string>{"up", "down"}) {
                            const bool down =
                                std::optional<std::string>(source) == sup::evdev_source(e.type, e.code, e.value);
                            push(speed.feed(source, down, fd));
                            push(states.feed(source, down, now, fd));
                        }
                    } else if (e.type == 1) {
                        auto source = sup::evdev_source(e.type, e.code, e.value, main);
                        if (speed_gate(source, e.value == 1, fd)) {
                            push(speed.feed(source, e.value == 1, fd));
                        }
                        if ((e.value == 0 || e.value == 1) && state_gate(source, e.value == 1)) {
                            push(states.feed(source, e.value == 1, now, fd));
                        }
                    }
                }
                if (e.type == 1 && (e.value == 0 || e.value == 1)) {
                    auto& own = codes[fd];
                    bool known = std::find(own.begin(), own.end(), int(e.code)) != own.end();
                    bool anbernic = std::find(own.begin(), own.end(), 312) != own.end();
                    auto button = known ? menu_button_action(e.code, anbernic) : std::nullopt;
                    if (!button && int(e.code) != starts[fd] &&
                        sup::evdev_source(e.type, e.code, e.value, main) == std::optional<std::string>("r")) {
                        r_held = e.value == 1;
                        if (e.value == 1 && shortcut.menu) {
                            take_chord(now);
                        }
                    }
                    if (button == std::optional<std::string>("menu") && e.value == 1 && r_held && !shortcut.menu) {
                        shortcut.feed(std::string("menu"), true, now);
                        take_chord(now);
                        continue;
                    }
                    if (button == std::optional<std::string>("menu") && e.value == 0 && chorded) {
                        chorded = false;
                        chord_released = now;
                    }
                    if (button == std::optional<std::string>("game-menu")) {
                        if (e.value == 1) {
                            actions.push_back(*button);
                        }
                        continue;
                    }
                    auto source = button                      ? button
                                  : int(e.code) == starts[fd] ? std::optional<std::string>("start")
                                                              : std::nullopt;
                    push(shortcut.feed(source, e.value == 1, now));
                }
            }
        }
        push(shortcut.poll(now));
        push(states.poll(now));
        if (actions.empty()) {
            return std::nullopt;
        }
        auto next = actions.front();
        actions.pop_front();
        return next;
    }

    bool speed_gate(const std::optional<std::string>& source, bool down, int device) {
        if (!speed_chord || source != std::optional<std::string>(speed.source)) {
            return true;
        }
        if (!down) {
            return speed.held.count(device) > 0;
        }
        if (!shortcut.menu) {
            return false;
        }
        shortcut.chord();
        chorded = true;
        return true;
    }

    // The same rule for the checkpoint buttons: on a game trigger they act only with Menu held.
    bool state_gate(const std::optional<std::string>& source, bool down) {
        if (!down || !source || (*source != states.save && *source != states.load)) {
            return true;
        }
        if (!sup::action_chorded(system, *source)) {
            return true;
        }
        if (!shortcut.menu) {
            return false;
        }
        shortcut.chord();
        chorded = true;
        return true;
    }

    void take_chord(double now) {
        shortcut.chord();
        chorded = true;
        if (now - chord_at >= .5) {
            chord_at = now;
            actions.push_back("screenshot");
        }
    }

    virtual bool chord_holds_menu(double now) const { return chorded || now - chord_released < .4; }

    virtual void discard_after_sleep() {
        actions.clear();
        shortcut = sup::Shortcut(profile.get("shortcut"), profile.get("shortcut_action"));
        speed.held.clear();
        states.cancel();
        suppressed_keys.clear();
        for (int fd : descriptors) {
            while (true) {
                auto d = sup::read_some(fd, sup::EVENT_SIZE * 64);
                if (!d || d->empty()) {
                    break;
                }
            }
            unsigned char bits[96] = {};
            if (!sup::ioctl_bytes(fd, sup::EVIOCGKEY_96, bits)) {
                continue;
            }
            for (int code = 0; code < 96 * 8; code++) {
                if (sup::bit_set(bits, code)) {
                    suppressed_keys.insert({fd, 1, code});
                }
            }
            for (int code : {16, 17}) {
                int32_t axis[6] = {};
                if (sup::ioctl_bytes(fd, sup::eviocgabs(code), axis) && axis[0]) {
                    suppressed_keys.insert({fd, 3, code});
                }
            }
        }
    }

    virtual void close() {
        for (int fd : descriptors) {
            ::close(fd);
        }
        descriptors.clear();
    }
};

// game_menu.GameMenu
class GameMenu {
public:
    struct Pending {
        std::string token, action;
        double began;
        bool quick = false; // a checkpoint button's save or load: no menu, no pause
    };

    struct SlotOperation {
        std::string operation;
        int slot;
        bool overwrite;
    };

    // The engine (not owned) and the rest, as game_menu.GameMenu(child, app, data, core, rom, environment, inputs, park).
    GameMenu(Child& child_, const fs::path& app_, const fs::path& data_, const std::string& core_, const fs::path& rom_,
             const Env& environment_, std::unique_ptr<MenuInput> inputs_, bool park)
        : GameMenu(std::make_unique<sup::ChildRef>(child_), app_, data_, core_, rom_, environment_, std::move(inputs_),
                   park) {}

    // Tests hand in a fake process.
    GameMenu(std::unique_ptr<sup::Proc> child_, const fs::path& app_, const fs::path& data_, const std::string& core_,
             const fs::path& rom_, const Env& environment_, std::unique_ptr<MenuInput> inputs_, bool park,
             bool hardware = true)
        : child_holder(std::move(child_)), child(*child_holder), app(app_), data(data_), core(core_), rom(rom_),
          can_park(park), player(player_root(data)), environment(menu_environment(environment_)) {
        hardware_watch = hardware;
        proc = hardware ? "/proc" : "";
        live = env_get(environment_, "RGDS_MENU_LIVE") == "1";
        threaded = env_get(environment_, "RGDS_THREADED_3D", "1") != "0";
        speed_state = fs::path((data / "session/emulator.control").string() + ".speed-state");
        fps = env_get(environment_, "RGDS_FPS") == "1";
        active_scale = env_get(environment_, "RGDS_ACTIVE_SCALE", "1");
        launch_hires = !(active_scale.empty() || active_scale == "1");
        if (sup::GameClocks::wanted(environment_, data)) {
            try {
                clocks = std::make_unique<sup::GameClocks>(data);
                auto held = clocks->hold();
                if (!held.empty()) {
                    sup::say("Clock floor held for " + join(held, ", "));
                }
            } catch (const std::exception& error) {
                clocks.reset();
                sup::warn(std::string("Clock floor not held: ") + error.what());
            }
        }
        active_smooth = env_get(environment_, "RGDS_3D_SMOOTH", "1");
        active_filter2d = env_get(environment_, "RGDS_2D_FILTER", "0");
        if (!env_get(environment_, "RGDS_FRAME_STATS").empty()) {
            stats_path = fs::path(env_get(environment_, "RGDS_FRAME_STATS"));
        }
        if (!env_get(environment_, "RGDS_OVERLAY_FILE").empty()) {
            overlay_path = fs::path(env_get(environment_, "RGDS_OVERLAY_FILE"));
        }
        inputs = inputs_ ? std::move(inputs_) : std::make_unique<MenuInput>();
        lid = std::make_unique<sup::LidSleep>(data);
        power_key = hardware ? std::make_unique<sup::PowerKey>() : std::make_unique<sup::PowerKey>(-1);
        idle = std::make_unique<sup::IdleWatch>("/dev/input", hardware);
        panels = std::make_unique<sup::PanelDim>();
        folder = data / "session";
        control = folder / "emulator.control";
        request = folder / "game-menu.request";
        status = folder / "game-menu.status";
        ready = folder / "game-menu.ready";
        trigger = side(".menu");
        home_trigger = side(".home");
        game_menu_trigger = side(".game-menu");
        block = side(".blocked");
        if (auto text = read_file(env_get(environment_, "RGDS_CTR_CONTENT"))) {
            running_content = ctr_content::parse(*text, nullptr).value_or(ctr_content::Set{});
        }
        began = sup::now();
        memory = MemoryGuard(began);
        make_dirs(folder);
        for (auto& path : {request, status, trigger, home_trigger, game_menu_trigger, block, side(".cheats"),
                           side(".net"), side(".manual"), side(".companion"), side(".scale"), folder / "game-menu.wake",
                           folder / "game-menu.audio-sleep", folder / "game-menu.audio-sleep.ready"}) {
            unlink_missing_ok(path);
        }
    }

    // A screenshot still being saved finishes on its own (the job removes its captures), as Python's daemon thread
    // was simply cut off.
    virtual ~GameMenu() {
        if (session_watch >= 0) {
            ::close(session_watch);
        }
    }

    GameMenu(const GameMenu&) = delete;
    GameMenu& operator=(const GameMenu&) = delete;

    // ---- state the runner reads --------------------------------------------------------------------------------
    std::unique_ptr<sup::Proc> child_holder;
    sup::Proc& child;
    fs::path app, data;
    std::string core;
    fs::path rom;
    bool can_park, parked = false;
    fs::path player;
    Env environment;
    bool live = false, restart = false, restart_same_core = false, reset_state = false;
    std::optional<SwitchGame> switch_target;
    bool switcher_requested = false;
    int view_request = 0;
    std::optional<SlotOperation> slot_operation;
    bool fast_forward = false, threaded = true, fps = false, launch_hires = false;
    // A Home or menu press that arrived while a checkpoint button's save or load was still under way.
    std::optional<std::string> held_key;
    fs::path speed_state;
    std::string active_scale, active_smooth, active_filter2d;
    std::unique_ptr<sup::GameClocks> clocks;
    std::optional<fs::path> stats_path, overlay_path;
    bool overlay_ready = false, direct_ready = false;
    std::unique_ptr<MenuInput> inputs;
    std::unique_ptr<sup::LidSleep> lid;
    std::unique_ptr<sup::PowerKey> power_key;
    std::unique_ptr<sup::IdleWatch> idle;
    std::unique_ptr<sup::PanelDim> panels;
    double timers_at = -1e18;
    int dim_after = 0, sleep_after = 0;
    fs::path folder, control, request, status, ready, trigger, home_trigger, game_menu_trigger, block;
    std::unique_ptr<sup::Proc> menu;
    std::optional<double> snapshot_deadline, shot_deadline;
    std::optional<double> snapshot_top_at; // when the menu's capture had its upper panel; the lower gets a grace
    std::unique_ptr<sup::Proc> shot_worker;

    struct ShotJob {
        std::vector<fs::path> taken;
        bool menu;
    } shot_job;

    bool paused = false;
    std::optional<Pending> pending;
    int sequence = 0;
    ctr_content::Set running_content; // the update, extra content and mods a 3DS game runs with
    bool slot_staged = false;         // the load under way is of a slot already put in the save point's place
    bool forced = false;              // the player ended a game that did not answer
    MemoryGuard memory{0};
    std::string memory_save;   // the token of the save-quit that low memory asked for
    bool memory_alarm = false; // the menu is opening because memory is low
    // inotify on the session folder (Linux, real hardware only): see wait_hint_ms.
    mutable int session_watch = -1;
    bool session_watch_tried = false;

    void drain_session_watch() {
#ifdef __linux__
        if (!session_watch_tried) {
            session_watch_tried = true;
            if (hardware_watch && is_dir(folder)) {
                session_watch = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
                if (session_watch >= 0 &&
                    ::inotify_add_watch(session_watch, folder.c_str(),
                                        IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE | IN_DELETE) < 0) {
                    ::close(session_watch);
                    session_watch = -1;
                }
            }
        }
        if (session_watch >= 0) {
            char buffer[4096];
            while (::read(session_watch, buffer, sizeof buffer) > 0) {}
        }
#endif
    }

    bool hardware_watch = true;
    fs::path proc; // where memory is read; tests have their own
    std::string last_request, accepted_request;
    double last_toggle = -10, began = 0;
    std::optional<double> menu_began;
    double menu_seconds = 0;
    std::optional<std::map<std::string, double>> open_stages;
    std::vector<std::pair<fs::path, std::string>> switch_games;

    // ---- the loop's surface ------------------------------------------------------------------------------------
    // Python slept 20 ms between polls. While anything is in flight (a request, the menu, a pause, a deadline, a key
    // held, the first seconds of the game) that cadence stays; otherwise the runner sleeps up to 100 ms, and on Linux
    // an inotify watch on the session folder wakes it the moment the bridge or the menu helper writes a file there
    // (the trigger files, the request, the result), so nothing that used to answer within 20 ms waits longer.
    int wait_hint_ms() const {
        if (session_watch < 0) {
            return 20;
        }
        const double now = sup::now();
        const bool busy = pending || menu || paused || snapshot_deadline || shot_deadline || slot_operation ||
                          switch_target || shot_worker || (inputs && !inputs->quiet(now)) ||
                          (power_key && !power_key->quiet()) || now - began < 5;
        return busy ? 20 : 100;
    }

    std::vector<int> wake_fds() const {
        auto fds = inputs ? inputs->fds() : std::vector<int>{};
        if (session_watch >= 0) {
            fds.push_back(session_watch);
        }
        if (power_key && power_key->fd >= 0) {
            fds.push_back(power_key->fd);
        }
        if (auto w = shot_worker_fd(); w >= 0) {
            fds.push_back(w);
        }
        return fds;
    }

    long long played_seconds() const {
        double current = menu_began ? sup::now() - *menu_began : 0;
        return std::max(0LL, (long long)std::floor(sup::now() - began - menu_seconds - current));
    }

    virtual std::optional<SwitchGame> completed_switch() {
        if (child.poll() && switch_target && switch_checkpoint_saved()) {
            return switch_target;
        }
        return std::nullopt;
    }

    fs::path side(const std::string& suffix) const { return fs::path(control.string() + suffix); }

    fs::path checkpoint() const { return player / "library" / game_key(rom) / ("auto-" + core + ".dss"); }

    bool has_checkpoint() const { return is_file(checkpoint()) && size_of(checkpoint()) > 0; }

    // DSCore says which resolution it is on: Automatic changes it without being asked.
    void read_active_scale() {
        if (const auto text = read_text(side(".scale"))) {
            if (const auto scale = parse_int(strip(*text)); scale && *scale > 0 && sup::rgds_scale(*scale)) {
                active_scale = std::to_string(*scale);
            }
        }
    }

    void publish(const std::string& state, const std::string& message = "", const OrderedFields& extra = {}) {
        read_active_scale();
        OrderedFields f = {{"state", state},
                           {"message", message},
                           {"core", core},
                           {"request_token", accepted_request},
                           {"active_scale", active_scale},
                           {"active_smooth", active_smooth},
                           {"active_filter2d", active_filter2d},
                           {"checkpoint", has_checkpoint() ? "1" : "0"},
                           {"live", live && !paused ? "1" : "0"},
                           {"fast_forward", fast_forward ? "1" : "0"},
                           {"fps", fps ? "1" : "0"},
                           {"threaded", threaded ? "1" : "0"},
                           {"view_request", std::to_string(view_request)},
                           {"view", switcher_requested ? "switcher" : "game-menu"}};
        f.insert(f.end(), extra.begin(), extra.end());
        write_fields(status, f, false);
    }

    void prepare_switcher() {
        auto source = read_fields(folder / "switcher-library.ini");
        switch_games.clear();
        // An EasyRPG game is its folder (its database is RPG_RT.ldb in every game): titled by the folder.
        std::string extension = fs::path(rom).extension().string();
        for (auto& c : extension) {
            c = char(std::tolower(static_cast<unsigned char>(c)));
        }
        const std::string title =
            extension == ".ldb" ? fs::path(rom).parent_path().filename().string() : sup::stem_of(rom);
        switch_games.emplace_back(resolve(rom), title);
        // Every system's games, ports among them (a script), but not PortMaster itself: it is a tool.
        for (int index = 0; index < 9; index++) {
            auto name = get(source, "game_" + std::to_string(index) + "_rom");
            if (name.empty() || name.find('\n') != std::string::npos || name.find('\r') != std::string::npos) {
                continue;
            }
            auto path = resolve(name);
            bool duplicate = false;
            for (auto& game : switch_games) {
                if (game.first == path) {
                    duplicate = true;
                }
            }
            auto name_only = sup::py_name(path.string());
            if (((name_only == "PortMaster.sh" || name_only == "Android.apk") &&
                 sup::folder_name(path.parent_path()) == "entry") ||
                !is_file(path) || duplicate) {
                continue;
            }
            switch_games.emplace_back(path,
                                      get(source, "game_" + std::to_string(index) + "_title", sup::stem_of(path)));
            if (switch_games.size() == 9) {
                break;
            }
        }
        OrderedFields values = {{"count", std::to_string(switch_games.size())}};
        for (size_t i = 0; i < switch_games.size(); i++) {
            values.emplace_back("game_" + std::to_string(i) + "_rom", switch_games[i].first.string());
            values.emplace_back("game_" + std::to_string(i) + "_title", switch_games[i].second);
        }
        write_fields(folder / "game-switcher.ini", values, false);
    }

    std::optional<SwitchGame> switch_choice(const std::string& index) {
        auto i = parse_int(index);
        if (!i || *i < -(long long)switch_games.size() || *i >= (long long)switch_games.size() || *i < 0 ||
            !is_file(switch_games[size_t(*i)].first)) {
            publish("error", "This game is no longer available.");
            return std::nullopt;
        }
        auto target = switch_games[size_t(*i)].first;
        if (target == resolve(rom)) {
            close_menu();
            return std::nullopt;
        }
        return SwitchGame{sup::engine_for(target), target};
    }

    virtual void switch_game(const std::string& index) {
        if (pending) {
            return;
        }
        auto target = switch_choice(index);
        if (!target) {
            return;
        }
        restart = false;
        switch_target = target;
        send("save-quit");
    }

    // Low memory closed the game, with the player's point saved.
    bool closed_for_memory() const {
        auto result = read_fields(side(".result"));
        return !memory_save.empty() && child.poll() && get(result, "token") == memory_save &&
               get(result, "state") == "saved" && has_checkpoint();
    }

    bool parks() const { return can_park && !restart && !switch_target && !path_exists(POWEROFF_REQUEST()); }

    bool keeps_no_checkpoints() const {
        return sup::contains(sup::NO_CHECKPOINTS(), sup::system_of(rom)) ||
               env_get(environment, "RGDS_NO_CHECKPOINTS") == "1";
    }

    bool switch_checkpoint_saved() const {
        auto result = read_fields(side(".result"));
        if (keeps_no_checkpoints()) {
            return pending && get(result, "token") == pending->token;
        }
        return pending && pending->action == "save-quit" && get(result, "token") == pending->token &&
               get(result, "state") == "saved" && has_checkpoint();
    }

    virtual void pause() {
        if (!paused && !child.poll()) {
            if (!stop_engine()) {
                sup::warn(
                    "RGDS menu: the engine still holds the shared mixer while stopped; menu sounds may wait for it.");
            }
            paused = true;
        }
    }

    virtual void resume_engine() {
        if (paused && !child.poll()) {
            child.send_signal(SIGCONT);
        }
        paused = false;
    }

    void stop_speed_for_menu() {
        auto stop = inputs->speed.pause();
        if (stop || get(read_fields(speed_state), "active") == "1") {
            request_speed("fast-forward-off");
        }
        fast_forward = false;
    }

    bool screenshot() {
        if (menu) {
            return screenshot_paused();
        }
        if (shot_deadline || snapshot_deadline || child.poll()) {
            return false;
        }
        if (env_get(environment, "RGDS_CONTROL_FILE").empty()) {
            return false;
        }
        for (auto suffix : {".capture-top.bmp", ".capture-bottom.bmp", ".capture-combined.bmp"}) {
            unlink_missing_ok(side(suffix));
        }
        write_text(side(".capture"),
                   "shot-" + std::to_string(::getpid()) + "-" + std::to_string(monotonic_ns()) + "\n");
        // A panel presents within a frame or two, but the bridge polls the request only every 100 ms and a busy
        // game can drop frames: a whole second before a panel is given up (the save is off the loop anyway).
        shot_deadline = sup::now() + 1.0;
        return true;
    }

    std::vector<std::pair<std::string, fs::path>> capture_files() const {
        return {{"top", side(".capture-top.bmp")},
                {"bottom", side(".capture-bottom.bmp")},
                {"combined", side(".capture-combined.bmp")}};
    }

    bool screenshot_paused() {
        bool any = false;
        for (auto& [_, path] : capture_files()) {
            any = any || is_file(path);
        }
        if (!any) {
            publish("paused", "No picture to save. Resume the game and press Menu + R.");
            return false;
        }
        save_shot(capture_files(), true);
        return true;
    }

    void poll_shot() {
        if (!shot_deadline) {
            return;
        }
        auto files = capture_files();
        auto request_path = side(".capture");
        bool done = !path_exists(request_path) || is_file(files[2].second);
        if (!done && sup::now() < *shot_deadline && !child.poll()) {
            return;
        }
        shot_deadline.reset();
        unlink_missing_ok(request_path);
        bool any = false;
        for (auto& [_, path] : files) {
            any = any || is_file(path);
        }
        if (any) {
            save_shot(files);
        } else {
            sup::warn("RGDS screenshot: no frame arrived");
        }
    }

    // The PNG (and the shutter click) off the loop: runtime/screenshots.py and sleep_sounds.py in a process.
    virtual void save_shot(const std::vector<std::pair<std::string, fs::path>>& files, bool from_menu = false) {
        poll_shot_worker();
        if (shot_worker) {
            if (from_menu) {
                publish("paused", "Still saving the last screenshot.");
            }
            return;
        }
        std::map<std::string, fs::path> taken;
        for (auto& [name, path] : files) {
            if (!is_file(path)) {
                continue;
            }
            auto target = folder / ("screenshot-" + name + ".bmp");
            try {
                if (from_menu) {
                    auto bytes = read_file(path);
                    if (!bytes) {
                        continue;
                    }
                    std::ofstream out(target, std::ios::binary | std::ios::trunc);
                    out << *bytes;
                    if (!out) {
                        continue;
                    }
                } else {
                    replace_file(path, target);
                }
                taken[name] = target;
            } catch (const OsError&) {}
        }
        shot_job = {{}, from_menu};
        for (auto& [_, path] : taken) {
            shot_job.taken.push_back(path);
        }
        auto arg = [&](const std::string& name) {
            return taken.count(name) ? taken[name].string() : std::string();
        };
        static const char* code =
            "import sys\nfrom pathlib import Path\nsys.path.insert(0, sys.argv[1])\n"
            "data, top, bottom, combined, rom, core, menu = sys.argv[2:9]\n"
            "if menu != '1':\n"
            "    try:\n        from sleep_sounds import play\n        play(Path(data), 'shutter')\n"
            "    except Exception:\n        pass\n"
            "try:\n    import screenshots\n    from library import game_key\n"
            "    saved = screenshots.save(Path(data), Path(top) if top else None, Path(bottom) if bottom else None,"
            " Path(combined) if combined else None, key=game_key(Path(rom)), title=screenshots.title_for(Path(rom)),"
            " system=core, rom=Path(rom))\n"
            "    screenshots.write_index(Path(data))\n    print('RGDS screenshot: ' + str(saved), flush=True)\n"
            "except (OSError, ValueError) as error:\n"
            "    print('RGDS screenshot: ' + str(error), file=sys.stderr, flush=True)\n    sys.exit(3)\n"
            "finally:\n    for name in (top, bottom, combined):\n        name and Path(name).unlink(missing_ok=True)\n";
        try {
            // rgds-run's own screenshots helper when the release has it (helpers_screenshots.hpp game-shot, the same
            // arguments and output); the Python job otherwise.
            auto runner = app / "bin/rgds-run";
            if (is_file(runner) && ::access(runner.c_str(), X_OK) == 0) {
                shot_worker = spawn_job({runner.string(), "screenshots", "game-shot", data.string(), arg("top"),
                                         arg("bottom"), arg("combined"), rom.string(), core, from_menu ? "1" : "0"});
            } else {
                shot_worker =
                    spawn_job({"python3", "-B", "-c", code, (app / "runtime").string(), data.string(), arg("top"),
                               arg("bottom"), arg("combined"), rom.string(), core, from_menu ? "1" : "0"});
            }
        } catch (const OsError& error) {
            sup::warn(std::string("RGDS screenshot: ") + error.what());
            if (from_menu) {
                publish("paused", "The screenshot could not be saved.");
            }
            for (auto& path : shot_job.taken) {
                sup::unlink_ok(path);
            }
        }
    }

    void poll_shot_worker() {
        if (!shot_worker || !shot_worker->poll()) {
            return;
        }
        finish_shot_worker();
    }

    void finish_shot_worker() {
        if (!shot_worker) {
            return;
        }
        auto code = shot_worker->poll().value_or(1);
        shot_worker.reset();
        if (shot_job.menu) {
            publish("paused", code == 0 ? "Screenshot saved to the Album." : "The screenshot could not be saved.");
        }
        for (auto& path : shot_job.taken) {
            sup::unlink_ok(path);
        }
        shot_job.taken.clear();
    }

    virtual int shot_worker_fd() const { return -1; }

    virtual void open() {
        if (menu || snapshot_deadline || child.poll()) {
            return;
        }
        if (shot_deadline) {
            shot_deadline = 0;
            poll_shot();
        }
        open_stages = std::map<std::string, double>{{"pressed", sup::now()}};
        stop_speed_for_menu();
        unlink_missing_ok(folder / "menu-background.bmp");
        if (!env_get(environment, "RGDS_CONTROL_FILE").empty()) {
            for (auto suffix : {".capture-top.bmp", ".capture-bottom.bmp", ".capture-combined.bmp"}) {
                unlink_missing_ok(side(suffix));
            }
            sup::touch(block);
            write_text(side(".capture"),
                       "menu-" + std::to_string(::getpid()) + "-" + std::to_string(monotonic_ns()) + "\n");
            snapshot_deadline = sup::now() + (live ? .25 : .18);
            snapshot_top_at.reset();
            return;
        }
        open_ready();
    }

    void poll_snapshot() {
        if (!snapshot_deadline) {
            return;
        }
        // The menu's Screenshot tile saves this capture, so both panels are waited for: stopping at the upper one
        // paused the game before the lower one presented, and the tile saved one screen (2026-12-06). A lower panel
        // that is not out 50 ms after the upper one (a one-window engine) is not waited for any longer.
        std::optional<fs::path> source;
        for (auto suffix : {".capture-top.bmp", ".capture-combined.bmp"}) {
            if (!source && is_file(side(suffix))) {
                source = side(suffix);
            }
        }
        const double now = sup::now();
        if (source && !snapshot_top_at) {
            snapshot_top_at = now;
        }
        const bool whole = source && (*source == side(".capture-combined.bmp") ||
                                      is_file(side(".capture-bottom.bmp")) || now - *snapshot_top_at >= .05);
        if (!whole && now < *snapshot_deadline && !child.poll()) {
            return;
        }
        snapshot_deadline.reset();
        snapshot_top_at.reset();
        unlink_missing_ok(side(".capture"));
        if (open_stages) {
            (*open_stages)[source ? "captured" : "capture_missed"] = sup::now();
        }
        if (source) {
            try {
                sup::top_panel(*source, folder / "menu-background.bmp");
            } catch (const std::exception&) {}
        }
        open_ready();
    }

    virtual void open_ready() {
        if (menu || child.poll()) {
            return;
        }
        view_request = 0;
        inputs->states.cancel();
        auto stop = inputs->speed.pause();
        if (stop) {
            request_speed(*stop);
        }
        fast_forward = get(read_fields(speed_state), "active", "0") == "1" && !stop;
        if (!live && !pending) {
            pause();
        }
        last_toggle = sup::now();
        sup::touch(block);
        unlink_missing_ok(ready);
        direct_ready = false;
        try {
            vault().publish();
        } catch (const std::exception& error) {
            sup::warn(std::string("Save gallery: ") + error.what());
        }
        if (!pending) {
            publish("paused", memory_alarm ? LOW_MEMORY_MESSAGE : "");
        }
        Env env = sup::clean_environment();
        for (auto key : {"XDG_RUNTIME_DIR",
                         "WAYLAND_DISPLAY",
                         "RGDS_SDL_LIBRARY",
                         "SDL_VIDEODRIVER",
                         "SDL_RENDER_DRIVER",
                         "SDL_RENDER_BATCHING",
                         "RGDS_LAUNCH_PROFILE",
                         "SDL_VIDEO_WAYLAND_ALLOW_LIBDECOR",
                         "TZ",
                         "RGDS_MENU_EXTERNAL",
                         "RGDS_SD_SHARED_MENU",
                         "RGDS_INPUT_PROFILE",
                         "RGDS_SESSION_PLATFORM",
                         "RGDS_TOP_DISPLAY",
                         "RGDS_BOTTOM_DISPLAY",
                         "RGDS_LID_DEV",
                         "RGDS_LID_WAKEUP",
                         "RGDS_TOUCH_DEV",
                         "RGDS_INPUT_AMBIGUOUS",
                         "RGDS_NO_CHECKPOINTS"}) {
            if (env_has(environment, key)) {
                env[key] = env_get(environment, key);
            }
        }
        env["RGDS_SYSTEM_MANAGED"] = "1";
        env["RGDS_VOLUME_EXTERNAL"] = "1";
        if (!live) {
            env["RGDS_MENU_READY_FILE"] = ready.string();
        }
        if (live) {
            env["RGDS_MENU_LIVE"] = "1";
            if (overlay_path) {
                env["RGDS_OVERLAY_FILE"] = overlay_path->string();
            }
        }
        overlay_ready = false;
        if (overlay_path && path_exists(*overlay_path)) {
            overlay_word(*overlay_path, 16);
            overlay_word(*overlay_path, 24);
        }
        bool switcher_ready = switcher_requested;
        try {
            prepare_switcher();
        } catch (const OsError& error) {
            switcher_ready = false;
            switch_games.clear();
            sup::warn(std::string("Game switcher unavailable: ") + error.what());
        }
        std::vector<std::string> command = {(app / "bin/rgds-launcher").string(),
                                            "--game-menu",
                                            "--app",
                                            app.string(),
                                            "--data",
                                            data.string(),
                                            "--game-core",
                                            core,
                                            "--game-rom",
                                            rom.string(),
                                            "--game-system",
                                            sup::system_of(rom)};
        if (switcher_ready) {
            command.push_back("--game-switcher");
        }
        if (env_get(env, "RGDS_SESSION_PLATFORM") == "independent" && !env_get(env, "RGDS_TOP_DISPLAY").empty() &&
            !env_get(env, "RGDS_BOTTOM_DISPLAY").empty()) {
            command.insert(command.end(),
                           {"--top-display", env["RGDS_TOP_DISPLAY"], "--bottom-display", env["RGDS_BOTTOM_DISPLAY"]});
        }
        try {
            menu = spawn_menu(command, env);
            memory_alarm = false;
            menu_began = sup::now();
            if (open_stages) {
                (*open_stages)["spawned"] = *menu_began;
            }
        } catch (const OsError&) {
            close_menu();
            throw;
        }
    }

    void report_open() {
        auto stages = open_stages;
        open_stages.reset();
        if (!stages || !stages->count("spawned")) {
            return;
        }
        double shown = sup::now();
        auto at = [&](const std::string& name) {
            return stages->count(name) ? (*stages)[name] : shown;
        };
        auto ms = [&](const std::string& start, const std::string& end) {
            return std::round((at(end) - (*stages)[start]) * 1000) / 1000 * 1000;
        };
        std::string capture = stages->count("captured")         ? "captured"
                              : stages->count("capture_missed") ? "capture_missed"
                                                                : "";
        double total = ms("pressed", "shown"), cap = capture.empty() ? 0 : ms("pressed", capture),
               handoff = capture.empty() ? ms("pressed", "spawned") : ms(capture, "spawned"),
               helper = ms("spawned", "shown");
        char line[200];
        std::snprintf(line, sizeof line, "RGDS menu: shown in %.0f ms (capture %.0f, handoff %.0f, helper %.0f)", total,
                      cap, handoff, helper);
        sup::say(std::string(line) + (capture == "capture_missed" ? " without a backdrop" : ""));
    }

    virtual void close_menu() {
        snapshot_deadline.reset();
        unlink_quiet(side(".capture"));
        for (auto base : {fs::path("/run/rgds/rewind"), side(".rewind")}) {
            for (auto suffix : {".thumbs", ".shown"}) {
                unlink_quiet(fs::path(base.string() + suffix));
            }
        }
        bool closing = menu != nullptr;
        long closing_pid = menu ? menu->pid() : 0;
        double started = rgds::run::monotonic();
        bool was_paused = paused;
        resume_engine();
        double resumed = rgds::run::monotonic();
        std::optional<double> terminated;
        bool killed = false;
        std::optional<int> exit_code;
        if (menu) {
            if (!menu->poll()) {
                terminated = rgds::run::monotonic();
                menu->terminate();
                if (!menu->wait(2)) {
                    killed = true;
                    sup::warn("RGDS menu: helper " + std::to_string(menu->pid()) +
                              " did not exit within 2 seconds; killing it.");
                    menu->kill();
                    menu->wait();
                }
            }
            exit_code = menu->poll();
            menu.reset();
        }
        unlink_missing_ok(ready);
        if (overlay_path && path_exists(*overlay_path)) {
            overlay_word(*overlay_path, 16);
        }
        if (menu_began) {
            menu_seconds += sup::now() - *menu_began;
            menu_began.reset();
        }
        unlink_missing_ok(trigger);
        unlink_missing_ok(home_trigger);
        unlink_missing_ok(game_menu_trigger);
        try {
            write_resume_mark();
        } catch (...) {
            unlink_missing_ok(block);
            resume_engine();
            throw;
        }
        unlink_missing_ok(block);
        resume_engine();
        if (closing && env_get(environment, "RGDS_LAUNCH_PROFILE") == "1") {
            Json j;
            j["type"] = "rgds-menu-close-profile";
            j["pid"] = (long long)closing_pid;
            j["was_paused"] = was_paused;
            j["started_monotonic"] = started;
            j["resumed_monotonic"] = resumed;
            j["terminated_monotonic"] = terminated ? Json(*terminated) : Json();
            j["ended_monotonic"] = rgds::run::monotonic();
            j["exit_code"] = exit_code ? Json(*exit_code) : Json();
            j["killed"] = killed;
            sup::say(json_dumps(j));
        }
    }

    void write_resume_mark() {
        write_fields(side(".resume"),
                     OrderedFields{{"monotonic", sup::pyfloat(sup::now())}, {"realtime", sup::pyfloat(sup::wall())}},
                     false);
    }

    sup::SaveLibrary vault() const { return sup::SaveLibrary(player, rom, core, app.filename().string(), app); }

    void slot_request(const std::string& action) {
        try {
            auto pieces = split(action, ':');
            auto operation = pieces[0];
            auto number = [&](size_t i) {
                if (i >= pieces.size()) {
                    throw std::out_of_range("index");
                }
                auto n = parse_int(pieces[i]);
                if (!n) {
                    throw LaunchError("invalid literal for int() with base 10: '" + pieces[i] + "'");
                }
                return int(*n);
            };
            if (operation == "slot-undo") {
                vault().undo_write();
                publish("paused", "Slot change undone.");
                return;
            }
            if (operation == "slot-delete") {
                int slot = number(1);
                vault().remove(slot);
                publish("paused", "Slot " + std::to_string(slot + 1) + " deleted.");
                return;
            }
            if (operation == "slot-export") {
                vault().export_slot(number(1));
                publish("paused", "Slot exported to userdata/exports.");
                return;
            }
            int slot;
            bool overwrite = false;
            if (operation == "slot-save") {
                slot = number(1);
                overwrite = pieces.size() > 2 && pieces[2] == "yes";
                if (vault().slots().find(std::to_string(slot)) && !overwrite) {
                    throw LaunchError("Confirm overwriting this slot.");
                }
            } else {
                slot = pieces.size() > 1 ? number(1) : 0;
            }
            if ((operation != "slot-save" && operation != "slot-load" && operation != "slot-undo-load") || slot < 0 ||
                slot >= 9) {
                throw LaunchError("Invalid save action.");
            }
            if (operation != "slot-save") {
                auto target = vault().load_target(operation == "slot-load" ? std::optional<int>(slot) : std::nullopt);
                if (sup::system_of(rom) == "3ds" && ctr_content::differs(target, running_content)) {
                    throw LaunchError(result_message("load-content", "load"));
                }
            }
            slot_operation = SlotOperation{operation, slot, operation == "slot-save" && overwrite};
            send("save");
        } catch (const std::out_of_range&) {
            slot_operation.reset();
            publish("error", "list index out of range");
        } catch (const std::exception& error) {
            slot_operation.reset();
            publish("error", error.what());
        }
    }

    void send(std::string action) {
        if (starts_with(action, "slot-")) {
            if (!pending) {
                slot_request(action);
            }
            return;
        }
        if (pending) {
            return;
        }
        auto pieces = split(action, ':');
        auto ints = [&](size_t from) {
            std::vector<long long> out;
            for (size_t i = from; i < pieces.size(); i++) {
                auto n = parse_int(pieces[i]);
                if (!n) {
                    return std::optional<std::vector<long long>>();
                }
                out.push_back(*n);
            }
            return std::optional<std::vector<long long>>(out);
        };
        if (starts_with(action, "threaded:")) {
            publish("error", "This engine has no live threading control.");
            return;
        }
        if (starts_with(action, "graphics:")) {
            auto v = ints(1);
            if (!v || v->size() != 3 || core != "rgds-experimental" || !sup::rgds_scale((*v)[0]) || (*v)[1] < 0 ||
                (*v)[1] > 1 || (*v)[2] < 0 || (*v)[2] > 3) {
                publish("error", "Invalid DSCore graphics setting.");
                return;
            }
        }
        if (starts_with(action, "filter2d:")) {
            auto mode = pieces.size() > 1 ? parse_int(pieces[1]) : std::nullopt;
            if (!mode || core != "rgds-experimental" || std::count(action.begin(), action.end(), ':') != 1 ||
                *mode < 0 || *mode > 5) {
                publish("error", "Invalid DSCore 2D filter.");
                return;
            }
        }
        if (starts_with(action, "adaptive:") &&
            (core != "rgds-experimental" || (action != "adaptive:0" && action != "adaptive:1"))) {
            publish("error", "This engine has no live heavy-scene control.");
            return;
        }
        if (starts_with(action, "play-graphics:")) {
            auto p = split_max(action, ':', 3);
            static const std::vector<std::string> valid = {"0", "1", "2", "3"}, seconds = {"0", "1", "2", "3", "4"};
            if (core != "rgds-play" || p.size() != 4 || !sup::contains(valid, p[1]) || !sup::contains(seconds, p[2]) ||
                !sup::frame_known(player, rom, p[3])) {
                publish("error", "Invalid graphics setting for this game.");
                return;
            }
        }
        if (starts_with(action, "play-color:")) {
            if (core != "rgds-play" || pieces.size() != 3 || !is_digits(pieces[1]) || !is_digits(pieces[2]) ||
                std::stoull(pieces[1]) >= sup::PALETTES().size() ||
                std::stoull(pieces[2]) >= sup::CORRECTIONS().size()) {
                publish("error", "Invalid colour setting for this game.");
                return;
            }
        }
        if (starts_with(action, "play-scale:") && (core != "rgds-play" || !tanuki::valid_choice(action.substr(11)))) {
            publish("error", "Invalid resolution for this game.");
            return;
        }
        if (starts_with(action, "cheat:")) {
            if (core != "rgds-experimental" && core != "rgds-play") {
                publish("error", "Cheats are available when a game runs with DSCore or RG DS Play.");
                return;
            }
            if (pieces.size() != 3 || !is_digits(pieces[1]) || (pieces[2] != "0" && pieces[2] != "1")) {
                publish("error", "Invalid cheat request.");
                return;
            }
        }
        if (starts_with(action, "rewind-")) {
            if (core != "rgds-experimental" && core != "rgds-play") {
                publish("error", "Rewind is available when a game runs with DSCore or RG DS Play.");
                return;
            }
            if (!(action == "rewind-open" ||
                  (pieces.size() == 2 &&
                   (pieces[0] == "rewind-show" || pieces[0] == "rewind-play" || pieces[0] == "rewind-back") &&
                   is_digits(pieces[1])))) {
                publish("error", "Invalid rewind request.");
                return;
            }
        }
        if (starts_with(action, "manual:") &&
            (core != "rgds-experimental" || (action != "manual:0" && action != "manual:1"))) {
            publish("error", "Manuals open here when a DS game runs with DSCore.");
            return;
        }
        if (starts_with(action, "companion:") &&
            (core != "rgds-experimental" || (action != "companion:0" && action != "companion:1"))) {
            publish("error", "This companion opens when its game runs with DSCore.");
            return;
        }
        if (starts_with(action, "shader:")) {
            auto choice = parse_int(action.substr(action.find(':') + 1)).value_or(-1);
            if (!sup::shader_supported(app, core, choice)) {
                publish("error", "This shader is unavailable for the current emulator.");
                return;
            }
        }
        if (action == "quit" && restart) {
            action = "save-quit";
        }
        if (keeps_no_checkpoints()) {
            if (action == "save" || action == "load") {
                publish("paused", "This game keeps no checkpoints. It has its own saves.");
                return;
            }
            if (action == "quit" || action == "save-quit") {
                action = parks() ? "park" : "quit-discard";
            }
        }
        if (action == "fast-forward" && !known_core(core)) {
            publish("paused", "Fast-forward is unavailable for this emulator.");
            return;
        }
        if (action == "load" && !has_checkpoint()) {
            publish("error", "No checkpoint saved for this emulator yet.");
            return;
        }
        sequence++;
        auto token = std::to_string(::getpid()) + "-" + std::to_string(sequence);
        write_then_replace(sup::with_suffix(control, ".pending"), control, token + " " + action + "\n");
        pending = Pending{token, action, sup::now()};
        sup::say("RGDS menu: " + token + " " + action);
        auto any_prefix = [&](std::initializer_list<const char*> prefixes) {
            for (auto p : prefixes) {
                if (starts_with(action, p)) {
                    return true;
                }
            }
            return false;
        };
        std::string message =
            switch_target                      ? "Saving before switching games…"
            : starts_with(action, "threaded:") ? "Changing 3D threading…"
            : any_prefix({"graphics:", "play-graphics:", "play-scale:", "play-color:", "filter2d:", "adaptive:"})
                ? "Applying graphics…"
            : starts_with(action, "shader:")                   ? "Applying shader…"
            : any_prefix({"rewind-", "manual:", "companion:"}) ? ""
            : starts_with(action, "cheat:")                    ? "Applying cheat…"
            : action == "online:0"                             ? "Turning online play off…"
            : starts_with(action, "online:")                   ? "Going online…"
            : action == "save-quit"
                ? (restart ? "Saving checkpoint before restarting…" : "Saving before returning home…")
            : action == "fast-forward"                                           ? "Changing speed…"
            : action == "quit" && sup::policy(player).second                     ? "Saving before returning home…"
            : (action == "quit" || action == "quit-discard" || action == "park") ? "Returning home…"
            : action == "save"                                                   ? "Saving checkpoint…"
                                                                                 : "Loading checkpoint…";
        publish("busy", message);
        resume_engine();
    }

    void request_speed(const std::string& action) {
        if (action != "fast-forward-on" && action != "fast-forward-off" && action != "fast-forward-toggle") {
            return;
        }
        sequence++;
        write_fields(side(".speed-request"),
                     OrderedFields{{"token", std::to_string(::getpid()) + "-speed-" + std::to_string(sequence)},
                                   {"action", action}},
                     false);
    }

    // A checkpoint button while playing: the bridge saves or loads and says so on the lower screen. No menu.
    void quick_state(const std::string& key) {
        if (menu || pending || paused || child.poll()) {
            return;
        }
        const std::string action = keeps_no_checkpoints() ? "quick-none"
                                   : key == "save-state"  ? "quick-save"
                                                          : "quick-load";
        sequence++;
        auto token = std::to_string(::getpid()) + "-" + std::to_string(sequence);
        write_then_replace(sup::with_suffix(control, ".pending"), control, token + " " + action + "\n");
        pending = Pending{token, action, sup::now(), true};
        sup::say("RGDS menu: " + token + " " + action);
    }

    // True while the bridge still works on a checkpoint button: the game must keep running until it answers.
    bool quick_waiting() {
        if (!pending || !pending->quick) {
            return false;
        }
        static const std::vector<std::string> over = {"saved",        "load-dispatched",   "save-failed",
                                                      "save-timeout", "save-net",          "load-failed",
                                                      "load-content", "quick-unavailable", "unknown"};
        auto result = read_fields(side(".result"));
        const bool answered = get(result, "token") == pending->token && sup::contains(over, get(result, "state"));
        // The bridge gives a save up after 7 s; a silent one must not hold Home for good.
        if (answered || child.poll() || sup::now() - pending->began > (pending->token == memory_save ? 30 : 10)) {
            pending.reset();
            return false;
        }
        return true;
    }

    virtual void force_quit() {
        forced = true;
        pending.reset();
        resume_engine();
        child.terminate();
        if (!child.wait(3)) {
            child.kill();
            child.wait();
        }
        publish("home");
    }

    // One turn of the supervisor (game_menu.GameMenu.poll).
    virtual void poll() {
        drain_session_watch();
        if (parked) {
            return;
        }
        poll_shot_worker();
        try {
            poll_snapshot();
        } catch (const OsError& error) {
            if (!std::exchange(memory_alarm, false)) {
                throw;
            }
            // No memory for the menu either: the game goes on, and so does its save.
            sup::warn(std::string("RGDS menu: ") + error.what());
            if (pending) {
                pending->quick = true;
            }
        }
        poll_shot();
        poll_bench();
        if (lid->poll(!pending && !child.poll())) {
            sleep_for_lid();
            return;
        }
        auto press = power_key->poll(!pending && !child.poll());
        if (press == std::optional<std::string>("sleep")) {
            panels->restore();
            sleep_for_lid(false);
            return;
        }
        if (press == std::optional<std::string>("poweroff")) {
            power_off_held();
            return;
        }
        if (poll_idle() || poll_memory()) {
            return;
        }
        auto key = inputs->poll();
        if (key && starts_with(*key, "fast-forward-")) {
            request_speed(*key);
            key.reset();
        }
        if (key == std::optional<std::string>("screenshot")) {
            if (!pending) {
                screenshot();
            }
            key.reset();
        }
        if (key == std::optional<std::string>("save-state") || key == std::optional<std::string>("load-state")) {
            quick_state(*key);
            key.reset();
        }
        if (quick_waiting()) {
            // Opening the menu would stop the game in the middle of its save: the press waits, and the bridge's own
            // trigger files stay where they are.
            if (key && held_key != std::optional<std::string>("home")) {
                held_key = std::move(key);
            }
            return;
        }
        if (held_key) {
            key = held_key;
            held_key.reset();
        }
        bool home = path_exists(home_trigger) || key == std::optional<std::string>("home");
        if (path_exists(home_trigger)) {
            unlink_missing_ok(home_trigger);
        }
        bool game_menu = path_exists(game_menu_trigger) || key == std::optional<std::string>("game-menu");
        unlink_missing_ok(game_menu_trigger);
        bool triggered = path_exists(trigger);
        if (triggered) {
            unlink_missing_ok(trigger);
            if (inputs->chord_holds_menu(sup::now())) {
                triggered = false;
            }
        }
        if (home && !pending && !child.poll()) {
            last_toggle = sup::now();
            if (!menu) {
                open();
            }
            restart = false;
            switch_target.reset();
            send("save-quit");
        } else if (game_menu && !pending && !child.poll()) {
            last_toggle = sup::now();
            switcher_requested = false;
            if (!menu) {
                open();
            } else {
                view_request++;
                publish("paused");
            }
        } else if ((key || triggered) && sup::now() - last_toggle >= .25) {
            last_toggle = sup::now();
            if (!menu) {
                switcher_requested = true;
                open();
            } else if (!pending) {
                switcher_requested = true;
                view_request++;
                publish("paused");
            }
        }
        if (!menu) {
            return;
        }
        auto speed = read_fields(speed_state);
        auto active = get(speed, "active");
        if ((active == "0" || active == "1") && fast_forward != (active == "1")) {
            fast_forward = active == "1";
            if (!pending) {
                publish("paused");
            }
        }
        if (live && overlay_path && !overlay_ready) {
            if (auto header = read_head(*overlay_path, 28); header && header->size() >= 28) {
                overlay_ready = sup::le32(*header, 0) == 0x52474453 && sup::le32(*header, 24) > 0;
            }
            if (overlay_ready) {
                report_open();
            }
            if (!overlay_ready && menu_began && sup::now() - *menu_began > 3) {
                close_menu();
                publish("error", "The overlay did not render. Game controls restored.");
                return;
            }
        }
        if (!live && !direct_ready) {
            if (auto text = read_text(ready)) {
                direct_ready = strip(*text) == std::to_string(menu->pid());
            }
            if (direct_ready) {
                report_open();
            }
            if (!direct_ready && menu_began && sup::now() - *menu_began > 5) {
                auto code = menu->poll();
                sup::warn("RGDS menu: helper " + std::to_string(menu->pid()) +
                          " did not present within 5 seconds; exit=" + (code ? std::to_string(*code) : "None") + ".");
                close_menu();
                publish("error", "The game menu did not render. Game controls restored.");
                return;
            }
        }
        auto req = read_fields(request);
        auto token = get(req, "token"), action = get(req, "action");
        if (!token.empty() && token != last_request) {
            last_request = token;
            if (!pending || action == "force-quit") {
                accepted_request = token;
            }
            if (action == "resume") {
                if (!pending) {
                    sup::say("RGDS menu: " + token + " resume");
                    switch_target.reset();
                    restart = false;
                    close_menu();
                }
                return;
            }
            static const std::vector<std::string> plain = {
                "save",       "load",     "quit",     "quit-discard", "fast-forward", "ds:blow",
                "ds:lid",     "fps:0",    "fps:1",    "threaded:0",   "threaded:1",   "adaptive:0",
                "adaptive:1", "manual:0", "manual:1", "companion:0",  "companion:1"};
            bool prefixed = false;
            for (auto p : {"shader:", "graphics:", "play-graphics:", "play-color:", "play-scale:", "filter2d:",
                           "cheat:", "rewind-", "slot-"}) {
                prefixed = prefixed || starts_with(action, p);
            }
            if (starts_with(action, "switch:")) {
                switch_game(action.substr(7));
            } else if (starts_with(action, "graphics:") && !pending && renderer_restart(action)) {
            } else if (action == "screenshot" && !pending) {
                screenshot_paused();
            } else if (starts_with(action, "online:") && !pending) {
                if (core == "rgds-experimental" &&
                    (action == "online:0" || action == "online:1" || action == "online:2")) {
                    send(action);
                } else {
                    relaunch("Restarting the game to change online play…");
                }
            } else if (starts_with(action, "relaunch:") && !pending) {
                auto what = action.substr(9);
                relaunch(what == "wireless-on"    ? "Restarting the game to turn on local wireless…"
                         : what == "wireless-off" ? "Restarting the game to turn off local wireless…"
                         : what == "microphone"   ? "Restarting the game to change the microphone…"
                                                  : "Restarting the game to apply the change…");
            } else if ((action == "restart" || action == "reset-state") && !pending) {
                switch_target.reset();
                reset_state = action == "reset-state";
                restart = true;
                restart_same_core = false;
                send("save-quit");
            } else if (sup::contains(plain, action) || prefixed) {
                send(action);
            } else if (action == "force-quit") {
                switch_target.reset();
                restart = false;
                force_quit();
            }
        }
        if (child.poll()) {
            publish("home");
            close_menu();
            return;
        }
        if (pending && pending->action == "park" && sup::now() - pending->began > 3) {
            sup::say("RGDS menu: park unanswered; returning home without keeping the game");
            pending.reset();
            can_park = false;
            send("quit-discard");
            return;
        }
        if (pending) {
            if (handle_result()) {
                return;
            }
            const bool for_memory = pending && pending->token == memory_save;
            if (pending && sup::now() - pending->began > (starts_with(pending->action, "graphics:") ? 45
                                                          : for_memory                              ? 30
                                                                                                    : 12)) {
                pending.reset();
                slot_staged = false;
                slot_operation.reset();
                switch_target.reset();
                if (reset_state) {
                    restart = false;
                    reset_state = false;
                }
                if (!live) {
                    pause();
                }
                publish("error", for_memory ? LOW_MEMORY_MESSAGE : result_message("unknown", ""));
            }
        } else if (auto code = menu->poll()) {
            sup::warn("RGDS menu: helper " + std::to_string(menu->pid()) + " exited with code " +
                      std::to_string(*code) + "; presented=" + ((live ? overlay_ready : direct_ready) ? "1" : "0") +
                      ".");
            restart = false;
            close_menu();
        }
    }

    // The engine's answer to the pending request; true when poll() must return right after.
    bool handle_result() {
        auto result = read_fields(side(".result"));
        if (get(result, "token") != pending->token) {
            return false;
        }
        auto state = get(result, "state");
        if (starts_with(state, "rewind-")) {
            pending.reset();
            if (state == "rewind-played") {
                close_menu();
                return true;
            }
            if (!live) {
                pause();
            }
            publish(state == "rewind-failed" || state == "rewind-unavailable" ? "error" : "paused",
                    state == "rewind-unavailable" ? "This game has nothing to rewind to yet."
                    : state == "rewind-failed"    ? "Could not rewind. Your game is unchanged."
                                                  : "",
                    {{"rewind", state}});
            return true;
        }
        if (state == "parked" || state == "park-unavailable") {
            pending.reset();
            if (state == "parked") {
                parked = true;
                close_menu();
                return true;
            }
            can_park = false;
            send("quit-discard");
            return true;
        }
        if (starts_with(state, "manual-")) {
            pending.reset();
            if (state == "manual-opened" || state == "manual-closed") {
                close_menu();
                return true;
            }
            if (!live) {
                pause();
            }
            publish("error", "Could not open the manual. Your game is unchanged.");
            return true;
        }
        if (starts_with(state, "companion-")) {
            pending.reset();
            if (state == "companion-opened" || state == "companion-closed") {
                close_menu();
                return true;
            }
            if (!live) {
                pause();
            }
            publish("error", "Could not open the companion. Your game is unchanged.");
            return true;
        }
        if (state == "online-applied" || state == "online-unavailable") {
            auto mode = pending->action.substr(pending->action.find(':') + 1);
            pending.reset();
            if (state == "online-unavailable") {
                relaunch("Restarting the game to change online play…");
                return true;
            }
            if (!live) {
                pause();
            }
            publish("paused", mode == "0"
                                  ? "Online play is off."
                                  : std::string("Online play is on with ") + (mode == "2" ? "WiiLink WFC" : "Wiimmfi") +
                                        ". Connect from the game's Nintendo WFC menu.");
            return true;
        }
        if (state == "ds-applied" || state == "ds-unavailable") {
            pending.reset();
            if (state == "ds-applied") {
                close_menu();
            } else {
                if (!live) {
                    pause();
                }
                publish("error", "DS controls are unavailable for this engine.");
            }
            return true;
        }
        if (state == "saved" && !has_checkpoint()) {
            state = "save-failed";
        }
        static const std::vector<std::string> finished = {"saved",
                                                          "loaded",
                                                          "load-dispatched",
                                                          "save-timeout",
                                                          "save-failed",
                                                          "save-net",
                                                          "load-failed",
                                                          "load-content",
                                                          "unknown",
                                                          "fast-forward-on",
                                                          "fast-forward-off",
                                                          "fast-forward-unavailable",
                                                          "shader-applied",
                                                          "shader-failed",
                                                          "shader-restart-required",
                                                          "fps-on",
                                                          "fps-off",
                                                          "threaded-on",
                                                          "threaded-off",
                                                          "threaded-failed",
                                                          "graphics-applied",
                                                          "graphics-failed",
                                                          "filter2d-applied",
                                                          "filter2d-failed",
                                                          "adaptive-on",
                                                          "adaptive-off",
                                                          "adaptive-failed",
                                                          "cheat-on",
                                                          "cheat-off",
                                                          "cheat-failed",
                                                          "play-graphics-applied",
                                                          "play-graphics-failed",
                                                          "play-color-applied",
                                                          "play-color-failed"};
        if (!sup::contains(finished, state)) {
            return false;
        }
        if (state == "saved" && (pending->action == "quit" || pending->action == "save-quit")) {
            return false; // wait for the exit
        }
        auto action = pending->action;
        const bool for_memory = pending->token == memory_save;
        if (switch_target && (state == "save-timeout" || state == "save-failed")) {
            switch_target.reset();
        }
        if (reset_state && (state == "save-timeout" || state == "save-failed")) {
            restart = false;
            reset_state = false;
        }
        pending.reset();
        if (slot_operation) {
            auto operation = *slot_operation;
            slot_operation.reset();
            try {
                if (state == "save-net") {
                    throw LaunchError(SAVE_NET_MESSAGE);
                }
                if (state != "saved") {
                    throw LaunchError("Current progress could not be saved. No slot was changed.");
                }
                auto v = vault();
                if (operation.operation == "slot-save") {
                    v.store(operation.slot, operation.overwrite, folder / "menu-background.bmp");
                } else {
                    if (operation.operation == "slot-load") {
                        v.stage_load(operation.slot);
                    } else {
                        v.undo_load();
                    }
                    send("load");
                    slot_staged = pending.has_value();
                    return true;
                }
            } catch (const std::exception& error) {
                if (!live) {
                    pause();
                }
                publish("error", error.what());
                return true;
            }
        }
        if (std::exchange(slot_staged, false) && state == "load-content") {
            try {
                vault().undo_load(); // the game goes on, so its own save point comes back
            } catch (const std::exception& error) {
                sup::warn(std::string("Save slot: ") + error.what());
            }
        }
        if (!live) {
            pause();
        }
        if (starts_with(state, "fast-forward-")) {
            fast_forward = ends_with(state, "-on");
        }
        auto game_ini = player / "library" / game_key(rom) / "game.ini";
        auto update_game = [&](const OrderedFields& values) {
            auto settings = sup::read_dict(game_ini);
            for (auto& [k, v] : values) {
                settings.set(k, v);
            }
            write_fields(game_ini, settings.items);
        };
        if (state == "fps-on" || state == "fps-off") {
            fps = state == "fps-on";
            if (!sup::try_write_fields(data / "performance.ini", {{"schema", "1"}, {"fps", fps ? "1" : "0"}})) {
                state = "fps-unsaved";
            }
        }
        try {
            if (state == "threaded-on" || state == "threaded-off") {
                threaded = state == "threaded-on";
                update_game({{"threaded_3d", threaded ? "1" : "0"}});
            }
        } catch (const OsError&) {
            state = "threaded-unsaved";
        }
        try {
            if (state == "adaptive-on" || state == "adaptive-off") {
                update_game({{"rgds_adaptive", state == "adaptive-on" ? "1" : "0"}});
            }
        } catch (const OsError&) {
            state = "adaptive-unsaved";
        }
        if (state == "filter2d-applied") {
            auto mode = std::to_string(*parse_int(split(action, ':')[1]));
            active_filter2d = mode;
            try {
                update_game({{"rgds_2d", mode}});
            } catch (const OsError&) {
                state = "filter2d-unsaved";
            }
        }
        if (state == "play-graphics-applied") {
            try {
                if (starts_with(action, "play-scale:")) {
                    sup::save_scale(player, rom, action.substr(11));
                } else {
                    auto p = split_max(action, ':', 3);
                    sup::save_view(player, rom, std::stoi(p[1]), std::stoi(p[2]), p[3]);
                }
            } catch (const OsError&) {
                state = "play-graphics-unsaved";
            }
        }
        if (state == "play-color-applied") {
            try {
                auto p = split(action, ':');
                sup::save_colour(player, rom, std::stoi(p[1]), std::stoi(p[2]));
            } catch (const OsError&) {
                state = "play-color-unsaved";
            }
        }
        if (state == "graphics-applied") {
            auto p = split(action, ':');
            auto scale = std::to_string(*parse_int(p[1])), smooth = std::to_string(*parse_int(p[2])),
                 skip = std::to_string(*parse_int(p[3]));
            active_scale = scale;
            active_smooth = smooth;
            try {
                update_game({{"rgds_scale", scale}, {"rgds_smooth", smooth}, {"frameskip", skip}});
            } catch (const OsError&) {
                state = "graphics-unsaved";
            }
        }
        static const std::vector<std::string> good = {"saved",
                                                      "loaded",
                                                      "load-dispatched",
                                                      "fast-forward-on",
                                                      "fast-forward-off",
                                                      "shader-applied",
                                                      "fps-on",
                                                      "fps-off",
                                                      "fps-unsaved",
                                                      "threaded-on",
                                                      "threaded-off",
                                                      "threaded-unsaved",
                                                      "graphics-applied",
                                                      "graphics-unsaved",
                                                      "filter2d-applied",
                                                      "filter2d-unsaved",
                                                      "adaptive-on",
                                                      "adaptive-off",
                                                      "adaptive-unsaved",
                                                      "cheat-on",
                                                      "cheat-off",
                                                      "play-graphics-applied",
                                                      "play-graphics-unsaved",
                                                      "play-color-applied",
                                                      "play-color-unsaved"};
        bool ok = sup::contains(good, state);
        const bool together =
            state == "fast-forward-unavailable" && get(read_fields(side(".net")), "live") == "1"; // a session
        publish(ok || state == "fast-forward-unavailable" || state == "shader-restart-required" ? "paused" : "error",
                for_memory && !ok ? LOW_MEMORY_MESSAGE
                : together        ? "Fast-forward is off while you play together."
                                  : result_message(state, action));
        return false;
    }

    static std::string result_message(const std::string& state, const std::string& action) {
        static const std::map<std::string, std::string> words = {
            {"saved", "Checkpoint saved."},
            {"loaded", "Checkpoint loaded."},
            {"load-dispatched", "Load requested. Resume to check your game."},
            {"load-content", "This save point was made with other updates or mods. Your game goes on."},
            {"unknown", "The emulator did not finish. Resume, retry, or return without saving."},
            {"fast-forward-on", "Fast-forward enabled."},
            {"fast-forward-off", "Normal speed."},
            {"fast-forward-unavailable", "Fast-forward is unavailable for this emulator."},
            {"graphics-applied", "Graphics applied. Your game keeps running."},
            {"play-graphics-applied", "Graphics applied. Your game keeps running."},
            {"play-color-applied", "Graphics applied. Your game keeps running."},
            {"play-graphics-unsaved", "Graphics applied for this session. Settings storage is unavailable."},
            {"play-color-unsaved", "Graphics applied for this session. Settings storage is unavailable."},
            {"play-graphics-failed", "Could not apply graphics. Your game is unchanged."},
            {"play-color-failed", "Could not apply graphics. Your game is unchanged."},
            {"graphics-unsaved", "Graphics applied for this session. Settings storage is unavailable."},
            {"graphics-failed", "Could not apply graphics. The previous renderer is still active."},
            {"filter2d-applied", "2D filter applied. Your game keeps running."},
            {"filter2d-unsaved", "2D filter applied for this session. Settings storage is unavailable."},
            {"filter2d-failed", "Could not apply the 2D filter. Your game is unchanged."},
            {"cheat-on", "Cheat enabled."},
            {"cheat-off", "Cheat disabled."},
            {"cheat-failed", "Could not change this cheat. Your game is unchanged."},
            {"adaptive-on", "Heavy 3D scenes changed. Your game keeps running."},
            {"adaptive-off", "Heavy 3D scenes changed. Your game keeps running."},
            {"adaptive-unsaved", "Heavy 3D scenes changed for this session. Settings storage is unavailable."},
            {"adaptive-failed", "Could not change heavy 3D scenes. Your game is unchanged."},
            {"threaded-on", "3D threading changed. No restart needed."},
            {"threaded-off", "3D threading changed. No restart needed."},
            {"threaded-unsaved", "3D threading changed for this session. Settings storage is unavailable."},
            {"threaded-failed", "Could not change 3D threading. Your game is unchanged."},
            {"fps-unsaved", "FPS changed for this session. Settings storage is unavailable."},
            {"fps-on", "FPS counter enabled."},
            {"fps-off", "FPS counter hidden."},
            {"shader-applied", "Shader applied."},
            {"shader-failed", "Could not apply this shader."},
            {"shader-restart-required", "Shader saved. Restart this game to apply it."},
            {"save-net", SAVE_NET_MESSAGE}};
        auto it = words.find(state);
        if (it != words.end()) {
            return it->second;
        }
        return std::string("Could not ") + (action == "load" ? "load" : "save") +
               ". Resume, retry, or return without saving.";
    }

    bool park_menu_audio() {
        if (!menu || menu->poll() || !sup::effects_volume(player)) {
            return false;
        }
        auto ready_file = folder / "game-menu.audio-sleep.ready";
        unlink_missing_ok(ready_file);
        unlink_missing_ok(folder / "game-menu.wake");
        sup::touch(folder / "game-menu.audio-sleep");
        double deadline = rgds::run::monotonic() + .35;
        while (!path_exists(ready_file) && !menu->poll() && rgds::run::monotonic() < deadline) {
            sleep_seconds(.005);
        }
        return true;
    }

    void poll_bench() {
        auto path = side(".bench");
        if (pending || core != "rgds-experimental" || !path_exists(path) || child.poll()) {
            return;
        }
        try {
            auto text = read_text(path);
            if (!text) {
                throw_errno(path.string());
            }
            auto words = sup::Hardware::split_ws(*text);
            std::vector<long long> v;
            for (auto& w : words) {
                auto n = parse_int(w);
                if (!n) {
                    throw LaunchError("invalid literal for int() with base 10: '" + w + "'");
                }
                v.push_back(*n);
            }
            if (v.size() != 3) {
                throw LaunchError("expected 3 values");
            }
            unlink_missing_ok(path);
            if (!(sup::rgds_scale(v[0]) && 0 <= v[1] && v[1] <= 5 && sup::shader_supported(app, core, v[2]))) {
                return;
            }
            auto game = player / "library" / game_key(rom) / "game.ini";
            make_dirs(game.parent_path());
            auto settings = sup::read_dict(game);
            settings.set("rgds_scale", std::to_string(v[0]));
            settings.set("rgds_2d", std::to_string(v[1]));
            settings.set("filter", std::to_string(v[2]));
            settings.set("rgds_adaptive", "0");
            settings.set("frameskip", "0");
            write_fields(game, settings.items);
        } catch (const std::exception& error) {
            sup::warn(std::string("RGDS bench request: ") + error.what());
            unlink_quiet(path);
            return;
        }
        switch_target.reset();
        reset_state = false;
        restart = true;
        restart_same_core = true;
        last_toggle = sup::now();
        if (!menu) {
            open();
        }
        send("save-quit");
    }

    void relaunch(const std::string& message) {
        switch_target.reset();
        reset_state = false;
        restart = true;
        restart_same_core = true;
        send("save-quit");
        if (pending && pending->action == "save-quit") {
            publish("busy", message);
        }
    }

    bool renderer_restart(const std::string& action) {
        auto p = split(action, ':');
        if (p.size() != 4) {
            return false;
        }
        auto scale = parse_int(p[1]), smooth = parse_int(p[2]), skip = parse_int(p[3]);
        if (!scale || !smooth || !skip) {
            return false;
        }
        if (core != "rgds-experimental" ||
            !(sup::rgds_scale(*scale) && 0 <= *smooth && *smooth <= 1 && 0 <= *skip && *skip <= 3)) {
            return false;
        }
        if ((*scale != 1) == launch_hires) {
            return false;
        }
        try {
            auto path = player / "library" / game_key(rom) / "game.ini";
            auto settings = sup::read_dict(path);
            settings.set("rgds_scale", std::to_string(*scale));
            settings.set("rgds_smooth", std::to_string(*smooth));
            settings.set("frameskip", std::to_string(*skip));
            write_fields(path, settings.items);
        } catch (const OsError&) {
            publish("error", "Could not save the new resolution. Check storage.");
            return true;
        }
        switch_target.reset();
        reset_state = false;
        restart = true;
        restart_same_core = true;
        send("save-quit");
        return true;
    }

    bool poll_idle() {
        double t = sup::now();
        if (t - timers_at >= 2) {
            timers_at = t;
            std::tie(dim_after, sleep_after) = sup::idle_timers(data);
        }
        double idle_for = idle->idle();
        if (dim_after && idle_for >= dim_after) {
            panels->dim();
        } else if (panels->dimmed()) {
            panels->restore();
        }
        bool playing = !pending && !menu && !child.poll();
        if (!(playing && sleep_after && idle_for >= sleep_after)) {
            return false;
        }
        panels->restore();
        sleep_for_lid(false);
        return true;
    }

    // Memory runs out: the game is saved and closed while there is room for it. One that keeps no save points is not
    // closed; its player is told.
    bool poll_memory() {
        const double now = sup::now();
        if (pending || child.poll() || !memory.due(now) || !memory.low(read_memory(proc), now)) {
            return false;
        }
        sup::say("Memory is low");
        const bool saves = !keeps_no_checkpoints();
        if (menu) {
            publish("paused", saves ? "" : LOW_MEMORY_MESSAGE);
        } else {
            memory_alarm = true;
            try {
                open();
            } catch (const OsError& error) {
                memory_alarm = false;
                sup::warn(std::string("RGDS menu: ") + error.what());
            }
        }
        if (!saves) {
            return true;
        }
        restart = false;
        switch_target.reset();
        send("save-quit");
        if (pending) {
            memory_save = pending->token;
            pending->quick = !menu && !memory_alarm;
            publish("busy", "Memory is low. Saving your game…");
        }
        return true;
    }

    virtual void power_off_after_sleep() {
        if (!path_exists(POWEROFF_REQUEST()) || pending || child.poll()) {
            return;
        }
        sup::say("Power off requested during sleep: saving and quitting");
        if (!menu) {
            open();
        }
        restart = false;
        switch_target.reset();
        send("save-quit");
    }

    void power_off_held() {
        try {
            sup::touch(POWEROFF_REQUEST());
        } catch (const OsError& error) {
            sup::say(std::string("Could not request power off: ") + error.what());
            return;
        }
        power_off_after_sleep();
    }

    // Sleep as for a closed lid (lid) or the power key / sleep timer: the engine and menu stopped around it.
    virtual void sleep_for_lid(bool lid_closed = true) {
        bool was_paused = paused, was_blocked = path_exists(block);
        sup::Proc* paused_menu = nullptr;
        bool audio_requested = false;
        try {
            sup::touch(block);
            if (auto stop = inputs->speed.pause()) {
                request_speed(*stop);
            }
            pause();
            if (menu && !menu->poll()) {
                audio_requested = park_menu_audio();
                menu->send_signal(SIGSTOP);
                paused_menu = menu.get();
            }
            lid->hardware->sleep(lid_closed, app);
        } catch (const std::exception& error) {
            sup::say(std::string("Lid sleep failed: ") + error.what());
            if (menu) {
                publish("error", "Could not sleep. Reopen the lid and try again.");
            }
        }
        try {
            power_key->after_sleep();
            inputs->discard_after_sleep();
            unlink_missing_ok(trigger);
            unlink_missing_ok(home_trigger);
            unlink_missing_ok(game_menu_trigger);
            write_resume_mark();
        } catch (const OsError& error) {
            sup::say(std::string("Could not clear sleep input: ") + error.what());
        }
        try {
            unlink_missing_ok(folder / "game-menu.audio-sleep");
            unlink_missing_ok(folder / "game-menu.audio-sleep.ready");
            if (paused_menu || audio_requested) {
                sup::touch(folder / "game-menu.wake");
            }
        } catch (const OsError& error) {
            sup::say(std::string("Could not restore menu audio: ") + error.what());
        }
        try {
            if (!was_blocked) {
                unlink_missing_ok(block);
            }
        } catch (const OsError& error) {
            sup::say(std::string("Could not restore sleep input gate: ") + error.what());
        }
        if (paused_menu && !paused_menu->poll()) {
            paused_menu->send_signal(SIGCONT);
        }
        if (!was_paused) {
            resume_engine();
        }
        last_toggle = sup::now();
        idle->touch();
        power_off_after_sleep();
    }

    void release_clocks() {
        auto held = std::move(clocks);
        if (held) {
            try {
                held->release();
            } catch (const std::exception& error) {
                sup::warn(std::string("Clock floor not released: ") + error.what());
            }
        }
    }

    virtual void close() {
        try {
            close_menu();
        } catch (...) {
            finish_close();
            throw;
        }
        finish_close();
    }

protected:
    // The menu helper (bin/rgds-launcher --game-menu). Tests record the command instead.
    virtual std::unique_ptr<sup::Proc> spawn_menu(const std::vector<std::string>& command, const Env& env) {
        SpawnOptions options;
        options.env = &env;
        return std::make_unique<sup::OwnedChild>(Child::spawn(command, options));
    }

    // A Python job off the loop (the screenshot's PNG).
    virtual std::unique_ptr<sup::Proc> spawn_job(const std::vector<std::string>& command) {
        return std::make_unique<sup::OwnedChild>(Child::spawn(command));
    }

    // SIGSTOP outside the shared mixer's critical section.
    virtual bool stop_engine() { return sup::stop_outside_mixer(child); }

private:
    void finish_close() {
        release_clocks();
        inputs->close();
        power_key->close();
        panels->restore();
        idle->close();
        if (overlay_path && !parked) {
            unlink_quiet(*overlay_path);
        }
        if (stats_path && is_file(*stats_path)) {
            auto stats = sup::read_dict(*stats_path);
            stats.set("core", core);
            stats.set("rom", rom.string());
            try {
                write_fields(data / "logs" / (core + "-performance.ini"), stats.items);
            } catch (...) {
                if (!parked) {
                    unlink_quiet(*stats_path);
                }
                throw;
            }
            if (!parked) {
                unlink_quiet(*stats_path);
            }
        }
    }

    static void overlay_word(const fs::path& path, long offset) {
        int fd = ::open(path.c_str(), O_WRONLY | O_CLOEXEC);
        if (fd < 0) {
            return;
        }
        uint32_t zero = 0;
        (void)!::pwrite(fd, &zero, sizeof zero, offset);
        ::close(fd);
    }

    static void write_text(const fs::path& path, const std::string& text) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw_errno(path.string());
        }
        out << text;
    }

    static std::vector<std::string> split_max(const std::string& s, char sep, int max) {
        std::vector<std::string> parts;
        size_t start = 0;
        while ((int)parts.size() < max) {
            auto at = s.find(sep, start);
            if (at == std::string::npos) {
                break;
            }
            parts.push_back(s.substr(start, at - start));
            start = at + 1;
        }
        parts.push_back(s.substr(start));
        return parts;
    }
};

} // namespace rgds::run
