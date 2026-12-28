#pragma once
// emulators.run / _run_games / _run_once: one game session, from the activity marker to the cleanup, and the
// switches and restarts inside it. The same order of steps, files, messages and exit codes as the Python.
#include "display_recover.hpp"
#include "launch_ports.hpp"

#include <poll.h>
#include <sys/socket.h>
#ifdef __linux__
#include <sched.h>
#endif

namespace rgds::run {

namespace launch_detail {

// SIGTERM ends the session the way Python's KeyboardInterrupt did (exit 143); SIGCHLD wakes the loop.
inline volatile sig_atomic_t terminated = 0;
inline int signal_pipe[2] = {-1, -1};

inline void on_signal(int number) {
    if (number == SIGTERM) {
        terminated = 1;
    }
    int saved = errno;
    if (signal_pipe[1] >= 0) {
        char c = 'x';
        (void)!::write(signal_pipe[1], &c, 1);
    }
    errno = saved;
}

inline void install_signals() {
    // Python ignores SIGPIPE (a write to a closed pipe is an error, not the end); children get it back (Child::spawn).
    ::signal(SIGPIPE, SIG_IGN);
    if (signal_pipe[0] < 0 && ::pipe(signal_pipe) == 0) {
        for (int fd : signal_pipe) {
            ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
            ::fcntl(fd, F_SETFD, FD_CLOEXEC);
        }
    }
    struct sigaction action{};
    action.sa_handler = on_signal;
    sigemptyset(&action.sa_mask);
    // SA_RESTART: a read or a waitpid elsewhere goes on after them (poll() still returns EINTR: callers retry it).
    action.sa_flags = SA_RESTART;
    ::sigaction(SIGTERM, &action, nullptr);
    action.sa_flags = SA_NOCLDSTOP | SA_RESTART;
    ::sigaction(SIGCHLD, &action, nullptr);
}

inline void drain_signal_pipe() {
    char buffer[64];
    while (signal_pipe[0] >= 0 && ::read(signal_pipe[0], buffer, sizeof buffer) > 0) {}
}

struct Interrupted {};

inline void check_interrupt() {
    if (terminated) {
        throw Interrupted{};
    }
}

// emulators.release_launcher_display: "R", then the launcher's "C" once SDL let go of both panels (10 s).
inline void release_launcher_display(int channel) {
    if (channel < 0) {
        return;
    }
    char r = 'R';
    while (::send(channel, &r, 1, 0) < 0) {
        if (errno == EINTR) {
            continue;
        }
        throw_errno("display handoff");
    }
    struct pollfd p = {channel, POLLIN, 0};
    double deadline = monotonic() + 10;
    while (true) {
        int left = int((deadline - monotonic()) * 1000);
        if (left <= 0) {
            throw OsError(0, "timed out");
        }
        int n = poll_retry(&p, 1, left);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0) {
            throw_errno("display handoff");
        }
        if (n == 0) {
            throw OsError(0, "timed out");
        }
        break;
    }
    char c = 0;
    ssize_t got;
    do {
        got = ::recv(channel, &c, 1, 0);
    } while (got < 0 && errno == EINTR);
    if (got < 0) {
        throw_errno("display handoff");
    }
    if (got != 1 || c != 'C') {
        throw OsError(0, "Launcher closed before display handoff");
    }
}

// emulators.keep_resume_note
inline void keep_resume_note(Plan& plan) {
    bool resumes = env_get(plan.env, "RGDS_NATIVE_AUTOLOAD") == "1" ||
                   std::find(plan.command.begin(), plan.command.end(), "--load-state") != plan.command.end();
    if (!resumes) {
        plan.env.erase("RGDS_RESUME_NOTE");
    }
}

// linux_platform.all_cpus: on RG DS OS the engine may use every CPU, not only the session's three.
class AllCpus {
#ifdef __linux__
    cpu_set_t before{};
    bool restore = false;
#endif
public:
    explicit AllCpus(bool wanted) {
#ifdef __linux__
        if (!wanted || !rgds_os()) {
            return;
        }
        if (::sched_getaffinity(0, sizeof before, &before) != 0) {
            return;
        }
        cpu_set_t all;
        CPU_ZERO(&all);
        long count = ::sysconf(_SC_NPROCESSORS_CONF);
        for (long i = 0; i < std::max(1L, count); i++) {
            CPU_SET(i, &all);
        }
        ::sched_setaffinity(0, sizeof all, &all);
        restore = true;
#else
        (void)wanted;
#endif
    }

    ~AllCpus() {
#ifdef __linux__
        if (restore) {
            ::sched_setaffinity(0, sizeof before, &before);
        }
#endif
    }
};

// Balanced's game boost (helpers_system.hpp power()): while an upscaled DS game runs, Balanced keeps the GPU at its top
// clock and lets the CPU reach its top one. simple_ondemand left the Mali at 400 MHz in Mario Kart DS 2x (the GPU is
// busy in short bursts the emulation waits on), and 1608 MHz held the emulation thread at its cap
// (docs/PERFORMANCE.md#balanced-game-boost). The marker is what power() reads, so a mode changed from the game menu
// keeps the boost; the other modes ignore it. A reboot or a new session clears a marker a crash left.
class PowerBoost {
    fs::path app, data;
    bool on = false;

    void apply() const {
        // Only Balanced changes; a missing or old (0) power line is Balanced too.
        auto fields = read_fields(data / "system.ini");
        auto found = fields.find("power");
        auto mode = found == fields.end() ? std::optional<long long>(2) : parse_int(found->second);
        if (!mode || (*mode != 0 && *mode != 2)) {
            return;
        }
        try {
            auto child =
                Child::spawn({(app / "bin/rgds-run").string(), "system", "power", "2", "--data", data.string()});
            if (child.wait().value_or(1) != 0) {
                std::cerr << "Power boost: the power helper failed" << std::endl;
            }
        } catch (const std::exception& error) {
            std::cerr << "Power boost: " << error.what() << std::endl;
        }
    }

public:
    static fs::path marker(const fs::path& data) { return data / "session/power-boost"; }

    // DS at 2x and up draws its 3D on the GPU (plan_impl.hpp sets DS_GPU3D with RGDS_VK_SCALE).
    static bool wanted(const Plan& plan) {
        return env_get(plan.env, "DS_GPU3D") == "1" && parse_int(env_get(plan.env, "RGDS_VK_SCALE")).value_or(1) > 1;
    }

    PowerBoost(fs::path app_, fs::path data_, bool wanted_) : app(std::move(app_)), data(std::move(data_)) {
        if (!wanted_ || !rgds_os() || !is_file(app / "bin/rgds-run")) {
            return;
        }
        try {
            atomic_write(marker(data), "1\n", false);
            on = true;
        } catch (const std::exception& error) {
            std::cerr << "Power boost: " << error.what() << std::endl;
            return;
        }
        apply();
    }

    ~PowerBoost() {
        if (!on) {
            return;
        }
        try {
            unlink_missing_ok(marker(data));
        } catch (const std::exception&) {}
        apply();
    }

    PowerBoost(const PowerBoost&) = delete;
    PowerBoost& operator=(const PowerBoost&) = delete;
};

inline void unlink_or_throw(const fs::path& p) {
    unlink_missing_ok(p);
}

// The direct link to a friend for a two-console session (runtime/play_link.py): up before the engine starts, Wi-Fi
// back when this goes. A link that fails leaves the game to start anyway; the engine then plays alone.
class PlayLink {
    std::optional<Child> helper;
    bool connected = false;

public:
    PlayLink(const fs::path& app, const fs::path& data, const std::string& folder, const std::string& friend_key) {
        auto ready = data / "session/play-link.ready";
        unlink_quiet(ready);
        try {
            helper = Child::spawn({"python3", "-B", S(app / "runtime/play_link.py"), folder, friend_key, S(ready)});
        } catch (const std::exception& error) {
            std::cerr << "Play link: " << error.what() << std::endl;
            return;
        }
        double deadline = monotonic() + 30;
        while (monotonic() < deadline) {
            auto reply = read_text(ready);
            if (reply && !reply->empty()) {
                connected = *reply == "up\n" && !helper->poll();
                std::cout << "Play link: " << *reply << std::flush;
                return;
            }
            if (helper->poll()) {
                break;
            }
            sleep_seconds(0.1);
        }
        std::cerr << "Play link: no answer" << std::endl;
    }

    bool up() const { return connected; }

    PlayLink(const PlayLink&) = delete;
    PlayLink& operator=(const PlayLink&) = delete;

    ~PlayLink() {
        if (helper) {
            helper->stop(40); // restoring Wi-Fi can take a while
        }
    }
};

// What _run_once returns: an exit code, or the game the switcher chose.
struct Outcome {
    int code = 0;
    std::optional<SwitchGame> next;
    bool saved = false; // a checkpoint to come back to
    bool again = false; // the same start once more: the GPU was reset under it
};

inline Outcome run_once(std::string core, const fs::path& app, const fs::path& data, const fs::path& rom_in,
                        int handoff, bool fresh_start, bool asked, direct_display::DirectDisplay& display) {
    make_dirs(data);
    auto player = player_root(data);
    auto marker = data / "session/core.json";
    auto original_rom = resolve(rom_in);
    // The engine: a child of this runner, or a game held behind Home taken back (not our child).
    std::unique_ptr<sup::Proc> child;
    PortMenu* port = nullptr;
    bool parked = false;
    VolumeWatch volume(data);
    std::unique_ptr<GameMenu> menu;
    std::unique_ptr<MenuInput> inputs;
    EngineLog engine_log(data, core, {}, app.string());
    // PortMaster itself, or Android, is a tool, not a game: no playtime, so it never shows in Recents or Last played.
    const auto tool = sup::py_name(original_rom.string());
    bool counted = core != "portmaster" || !((tool == "PortMaster.sh" || tool == "Android.apk") &&
                                             sup::folder_name(original_rom.parent_path()) == "entry");
    auto totals = playtime(player, original_rom);
    long long accumulated = totals.first, sessions = totals.second;
    std::optional<double> began;
    auto started = utc_iso_now();
    Plan plan;
    std::string failure; // the runtime error engine_log.finish records
    std::unique_ptr<PowerBoost> boost;
    std::unique_ptr<GpuProfiling> gpu_load;
    std::unique_ptr<PlayLink> link;
    const auto trying = player / "library" / game_key(original_rom) / "addons.trying";

    auto cleanup = [&] {
        try {
            const bool counts = menu && menu->played_seconds() >= together::LONG_ENOUGH;
            if (counts && env_has(plan.env, "RGDS_PLAY_LINK")) {
                together::finish(player, core, original_rom, env_get(plan.env, "RGDS_CTR_WIRELESS"),
                                 read_fields(menu->side(".net")), iso_timestamp(started).value_or(0), wall_time());
            }
        } catch (const std::exception& error) {
            std::cerr << "Could not remember the session: " << error.what() << std::endl;
        }
        gpu_load.reset();
        link.reset();
        boost.reset(); // Balanced's own clocks again, before the launcher draws (a held game keeps no boost)
        if (inputs) {
            inputs->close();
        }
        long long seconds = menu ? menu->played_seconds() : began ? (long long)(monotonic() - *began) : 0;
        if (menu) {
            try {
                menu->close();
            } catch (const std::exception& error) {
                std::cerr << "Game-menu cleanup: " << error.what() << std::endl;
            }
        }
        // A failed menu/IPC helper must not leave a live engine behind (a game held behind Home stays).
        if (child && !parked && !child->poll()) {
            stop_proc(*child, 5);
        }
        try {
            engine_log.finish(child ? child->poll() : std::nullopt, failure);
        } catch (const std::exception& error) {
            std::cerr << "Could not save engine diagnostics: " << error.what() << std::endl;
        }
        // The engine is gone and the launcher has not taken the panels back: a display controller stuck by the handback
        // is put right here, before the launcher draws onto a black panel (display_recover.hpp). A held game keeps them.
        if (!parked && rgds_os()) {
            try {
                display::recover(false);
            } catch (const std::exception& error) {
                std::cerr << "Display check: " << error.what() << std::endl;
            }
        }
        try {
            volume.close();
        } catch (const std::exception& error) {
            std::cerr << "Volume cleanup: " << error.what() << std::endl;
        }
        try {
            if (began && counted) {
                record_playtime(player, original_rom, accumulated + seconds, sessions + 1, started, seconds);
            }
        } catch (const std::exception&) {
            std::cerr << "Could not save playtime." << std::endl;
        }
        try {
            unlink_missing_ok(marker);
        } catch (const std::exception& error) {
            std::cerr << "Could not clear game activity: " << error.what() << std::endl;
        }
    };

    Outcome outcome;
    try {
        if (read_only_filesystem(data)) {
            throw OsError(EROFS, "[Errno 30] Game storage is read-only. Start the writable internal RGDS installation; "
                                 "your saves were preserved.");
        }
        {
            // Serialize the launch marker with deployment's check+stop operation.
            FileLock lock(data / "session/activity.lock");
            Json record;
            record["pid"] = (long long)::getpid();
            auto me = process_identity(::getpid());
            record["start"] = me ? Json(*me) : Json();
            record["core"] = core;
            write_record(marker, record);
        }
        quick_resume::invalidate(player);
        fresh_start = fresh_start || together::starts_over(player, core, original_rom, asked);
        // A game held behind Home comes back if it is this one; anything else ends it first (its RAM and GPU).
        auto held = held_game::find(data);
        if (held &&
            (fresh_start || held->string_or("core") != core || held->string_or("rom") != original_rom.string())) {
            held_game::end(data);
            held.reset();
        }
        auto rom = resolve_rom(rom_in, data, core);
        std::string content = "plain"; // the update and mods of a 3DS game
        if (core == PLAY_CORE && system_of(original_rom) == "3ds") {
            const bool wireless = wireless_3ds(data, rom, false);
            if (!wireless && asks_nothing(player) && is_file(trying)) {
                ::setenv("RGDS_CTR_PLAIN", "1", 1); // the launcher offers this to everyone else
            }
            content = chosen_3ds_set(data, rom, original_rom, fresh_start, wireless).id();
        }
        save_guard::protect(player, core, rom, original_rom,
                            app.filename().string() + (content == "plain" ? "" : "-" + content));
        plan = launch_plan(core, app, data, rom, true, original_rom, fresh_start);
        check_plan(plan, data, player, core);
        if (content != "plain") {
            make_dirs(trying.parent_path());
            atomic_write(trying, content + "\n"); // still there at the next start: the game stopped at once
        }
        boost = std::make_unique<PowerBoost>(app, data, PowerBoost::wanted(plan));
        gpu_load = std::make_unique<GpuProfiling>(env_get(plan.env, "RGDS_3DS_AUTO") == "1" ||
                                                  env_has(plan.env, "RGDS_DS_AUTO_FILE"));
        engine_log.command = plan.command;
        engine_log.cwd = plan.cwd;
        auto overlay =
            "/dev/shm/rgds-menu-" + std::to_string(::getpid()) + "-" + std::to_string(monotonic_ns()) + ".frame";
        plan.env["RGDS_OVERLAY_FILE"] = overlay;
        plan.env["RGDS_FRAME_STATS"] = overlay + ".stats";
        if (is_file(app / "assets/fonts/rounded-20.rgf")) {
            plan.env["RGDS_FONT_DIR"] = (app / "assets/fonts").string();
        }
        if (auto colours = hud_theme(app, player)) {
            plan.env["RGDS_HUD_THEME"] = *colours;
        }
        for (auto& [k, v] : hud_words(app, player)) {
            plan.env[k] = v;
        }
        keep_resume_note(plan);
        std::cout << "Launching " << core << ": " << rom.string() << std::endl;
        for (auto name : {"emulator.control", "emulator.control.result", "emulator.control.speed-request",
                          "emulator.control.speed-state"}) {
            unlink_missing_ok(data / "session" / name);
        }
        // Fail before opening audio if the mixer cannot be controlled.
        volume.start();
        plan.env["RGDS_VOLUME_KEYS"] = volume.has_descriptors() ? "1" : "0";
        inputs = std::make_unique<MenuInput>(data, original_rom);
        plan.env["RGDS_MENU_EXTERNAL"] = inputs->has_descriptors() ? "1" : "0";
        check_interrupt();
        if (auto friend_key = env_get(plan.env, "RGDS_PLAY_LINK"); !friend_key.empty()) {
            link = std::make_unique<PlayLink>(app, data, env_get(plan.env, "RGDS_PLAY_LINK_FOLDER"), friend_key);
            if (!link->up()) {
                link.reset();
                if (plan.env.count("RGDS_CTR_WIRELESS")) {
                    throw LaunchError("Could not start the direct wireless link.");
                }
                // DSCore reads both the global and per-game profiles before its peer search.
                auto root = player / "emulators" / core;
                apply_ds_profile(root / "home", root / "config.ini", rom, {{"net", {{"mode", "off"}}}});
                plan.env.erase("DS_TWIN_WAITING_FILE");
                plan.env.erase("RGDS_PLAY_LINK");
                plan.env.erase("RGDS_PLAY_LINK_FOLDER");
            }
        }
        check_interrupt();
        release_launcher_display(handoff);
        if (!port_runner::is_android(original_rom)) {
            port_runner::stop_android(app);
        }
        {
            auto wanted = plan.display.empty() ? std::string("wayland") : plan.display;
            // Twice a GPU reset under a starting KMS engine: this game goes back to Weston.
            if (wanted == "kms" && display.gpu_resets >= 2) {
                wanted = "wayland";
            }
            if (display.prepare(wanted) != (plan.display.empty() ? std::string("wayland") : plan.display)) {
                direct_display::use_wayland(plan.env, plan.wayland);
                plan.command = plan.wayland_command;
            }
        }
        std::function<void()> preexec;
        std::vector<int> inherited;
        if (core == "portmaster") {
            // The menu helper maps its windows before the port, so the port keeps keyboard focus.
            auto made = std::make_unique<PortMenu>(app, data, core, original_rom, plan.env, std::move(inputs));
            port = made.get();
            menu = std::move(made);
            port->start_companion();
            inherited = port->port_leases(plan.env); // RG DS OS: the top panel's DRM lease
            port_runner::prepare_binds();
            preexec = port_runner::enter_port;
        }
        if (held) {
            if (auto back = attach_held(*held, data, engine_log)) {
                child = std::move(back);
                // Its menu files (the overlay, the frame statistics) are the ones it was started with.
                if (auto kept = held->find("env"); kept && kept->is_object()) {
                    for (auto& [k, v] : kept->object()) {
                        if (v.is_string()) {
                            plan.env[k] = v.str();
                        }
                    }
                }
            }
        }
        if (!child) {
            // RG DS Play pinned to the emulation core keeps its other threads on the session's CPUs; every other game
            // places its own threads and needs all of them.
            std::optional<Child> spawned;
            {
                AllCpus cpus(!env_has(plan.env, "RGDS_PLAY_CPU"));
                SpawnOptions options;
                options.cwd = plan.cwd;
                options.env = &plan.env;
                options.capture_stdout = true;
                options.pass_fds = inherited;
                options.preexec = [&preexec] {
                    // When memory runs out the kernel ends the game, not the launcher.
                    if (int fd = ::open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC); fd >= 0) {
                        (void)!::write(fd, "500", 3);
                        ::close(fd);
                    }
                    if (preexec) {
                        preexec();
                    }
                };
                spawned = Child::spawn(plan.command, options);
            }
            engine_log.start(spawned->stdout_fd);
            spawned->stdout_fd = -1;
            child = std::make_unique<sup::OwnedChild>(std::move(*spawned));
        }
        began = monotonic();
        if (port) {
            port->attach(*child);
        } else {
            menu = std::make_unique<GameMenu>(std::make_unique<ProcRef>(*child), app, data, core, original_rom,
                                              plan.env, std::move(inputs), held_game::holdable(core, original_rom));
        }
        double checkpoint_at = *began;
        bool tried = false;
        bool gpu_reset = false;
        bool kms = env_get(plan.env, "SDL_VIDEODRIVER") == "KMSDRM";
        while (!child->poll() && !menu->parked) {
            menu->poll();
            // The Mali driver can reset the GPU under an engine starting on KMS; PanVK's 3D then stays broken for the
            // whole process. Start the engine again instead.
            if (kms && engine_log.gpu_faults > 0 && monotonic() - *began < 30) {
                std::cout << "Direct display: GPU jobs failed while the engine started; restarting it" << std::endl;
                display.gpu_resets++;
                gpu_reset = true;
                stop_proc(*child, 3);
                break;
            }
            if (counted && monotonic() - checkpoint_at >= 30) {
                record_playtime(player, original_rom, accumulated + menu->played_seconds(), sessions + 1, started,
                                menu->played_seconds());
                checkpoint_at = monotonic();
            }
            if (!tried && menu->played_seconds() >= 60) {
                unlink_missing_ok(trying);
                tried = true;
            }
            check_interrupt();
            // Sleep until the menu needs time, something it watches wakes, the engine ends, or a checkpoint is due.
            double now = monotonic();
            int timeout = std::max(0, menu->wait_hint_ms());
            if (counted) {
                timeout = std::min(timeout, std::max(0, int((checkpoint_at + 30 - now) * 1000) + 1));
            }
            if (kms && now - *began < 30) {
                timeout = std::min(timeout, 100);
            }
            std::vector<struct pollfd> fds;
            for (int fd : menu->wake_fds()) {
                fds.push_back({fd, POLLIN, 0});
            }
            fds.push_back({signal_pipe[0], POLLIN, 0});
            if (!child->poll() && timeout > 0) {
                ::poll(fds.data(), nfds_t(fds.size()), timeout);
            }
            drain_signal_pipe();
            check_interrupt();
        }
        int result;
        if (menu->parked) {
            // Return home kept the game: stopped where it is (never inside the shared mixer) until launched again.
            sup::stop_outside_mixer(*child);
            held_game::record(data, pid_t(child->pid()), core, original_rom, plan.env, started);
            parked = true;
            std::cout << "Holding " << original_rom.string() << " behind Home" << std::endl;
            result = 0;
        } else {
            // Deliver the completed exit to the pause UI before closing its process.
            menu->poll();
            result = child->wait().value_or(0);
        }
        if (port) {
            result = port->port_result(result);
        }
        if (result == 0 || menu->forced || gpu_reset) {
            unlink_missing_ok(trying); // the player closed it, or the start itself went wrong
        }
        if (menu->closed_for_memory()) {
            write_fields(player / "resume/memory.ini", OrderedFields{{"schema", "1"},
                                                                     {"rom", original_rom.string()},
                                                                     {"core", core},
                                                                     {"time", std::to_string((long long)wall_time())}});
        }
        if (gpu_reset) {
            outcome.code = 76; // the same engine again (run() keeps the display state)
            outcome.again = true;
        } else if (result == 1 &&
                   std::find(plan.command.begin(), plan.command.end(), "--load-state") != plan.command.end() &&
                   engine_log.state_refused > 0) {
            // DSCore stops on a --load-state it cannot read. The game must still start; the file is in the save history.
            std::cerr << core << " refused the resume point; starting the game without it" << std::endl;
            outcome.code = 77;
        } else {
            if (result == 4 && plan.env.count("RGDS_CTR_CONTENT")) { // the engine's word for it (content_open)
                launch_message(data, "An update or mod does not fit this game. Turn it off in Updates & mods.");
            }
            if (result) {
                std::cerr << core << " exited with code " << result << ". Diagnostics: " << engine_log.path.string()
                          << std::endl;
            }
            if (result == 0 && core != "portmaster") { // quick resume reopens engines, not ports
                double since = iso_timestamp(started).value_or(wall_time());
                keep_last_frame(data, player, original_rom, since, core);
                try {
                    quick_resume::record_exit(player, original_rom, core, since);
                } catch (const OsError& error) {
                    std::cerr << "Quick resume was not armed: " << error.what() << std::endl;
                }
            }
            std::optional<SwitchGame> chosen;
            if (result == 0) {
                chosen = menu->completed_switch();
            }
            if (chosen) {
                std::cout << "Switching to " << chosen->core << ": " << chosen->rom.string() << std::endl;
                outcome.next = chosen;
            } else if (result == 0 && menu->restart && menu->restart_same_core) {
                outcome.code = 76;
                outcome.saved = !menu->keeps_no_checkpoints();
            } else if (result == 0 && menu->restart) {
                outcome.code = menu->reset_state ? 77 : 75;
                outcome.saved = !menu->reset_state && !menu->keeps_no_checkpoints();
            } else {
                outcome.code = result >= 0 ? result : 128 - result;
            }
        }
    } catch (const Interrupted&) {
        if (menu) {
            menu->close();
        }
        if (child && !child->poll()) {
            stop_proc(*child, 5);
        }
        unlink_missing_ok(trying);
        outcome = Outcome{143, std::nullopt};
    } catch (const std::exception& error) {
        failure = error.what();
        cleanup();
        throw;
    }
    cleanup();
    return outcome;
}

inline void set_env(const char* key, const std::optional<std::string>& value) {
    if (value) {
        ::setenv(key, value->c_str(), 1);
    } else {
        ::unsetenv(key);
    }
}

inline int run_games(std::string core, const fs::path& app, const fs::path& data, fs::path rom, int handoff,
                     direct_display::DirectDisplay& display) {
    // The launcher's Starting games said From the start: this launch only, so a restart or a switch inside the
    // session goes by its own rules again.
    auto start_fresh = getenv_opt("RGDS_START_FRESH");
    ::unsetenv("RGDS_START_FRESH");
    bool fresh_start = start_fresh.value_or("") == "1";
    // It asked the player and heard Continue: again this launch only.
    bool asked = getenv_opt("RGDS_FORCE_AUTOLOAD").value_or("") == "1";
    bool switching = false;
    while (true) {
        auto previous_autoload = getenv_opt("RGDS_FORCE_AUTOLOAD");
        Outcome result;
        try {
            if (switching) {
                ::setenv("RGDS_FORCE_AUTOLOAD", "1", 1);
            }
            result = run_once(core, app, data, rom, handoff, fresh_start, asked, display);
        } catch (...) {
            set_env("RGDS_FORCE_AUTOLOAD", previous_autoload);
            throw;
        }
        set_env("RGDS_FORCE_AUTOLOAD", previous_autoload);
        handoff = -1;
        if (result.again) {
            continue;
        }
        ::unsetenv("RGDS_CTR_PLAIN"); // Start without updates and mods: that start only
        asked = false;
        if (result.next) {
            core = result.next->core;
            rom = result.next->rom;
            fresh_start = false;
            switching = true;
            continue;
        }
        if (result.code != 75 && result.code != 76 && result.code != 77) {
            return result.code;
        }
        fresh_start = result.code == 77;
        // A checkpoint saved to come back to is resumed whatever Auto load says; a session keeps none.
        switching = result.saved;
        // 76: the same engine with another renderer (3D resolution change).
        if (fresh_start || result.code == 76) {
            continue;
        }
        auto player = player_root(data);
        int option = game_options_core(player, rom);
        auto defaults = read_fields(player / "preferences.ini");
        long long selection = option;
        if (option < 0) {
            auto parsed = parse_int(get(defaults, "core", "4"));
            if (!parsed) {
                throw LaunchError("invalid literal for int() with base 10: '" + get(defaults, "core", "4") + "'");
            }
            selection = *parsed;
        }
        if (selection >= 0 && selection < (long long)CORES().size()) {
            core = CORES()[size_t(selection)];
        }
        core = engine_for(rom, core); // DSCore for DS games, RG DS Play for other systems
    }
}

} // namespace launch_detail

inline int run(const LaunchArgs& args) {
    launch_detail::install_signals();
    // Weston stays stopped across restarts and switches between KMS engines, and is back before the launcher reopens.
    direct_display::DirectDisplay display(args.data);
    try {
        int code = launch_detail::run_games(args.core, args.app, args.data, args.rom, args.handoff_fd, display);
        display.restore();
        return code;
    } catch (...) {
        try {
            display.restore();
        } catch (...) {}
        throw;
    }
}

} // namespace rgds::run
