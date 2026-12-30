// rgds-run's supervisor (src/runtime/supervisor_*.hpp) held to runtime/game_menu.py's tests: the same scenarios as
// tests/test_game_menu.py, test_lid_sleep.py and test_idle_watch.py, with fake processes, pipes for evdev nodes,
// temporary folders and a clock the test moves. Built and run by tests/test_rgds_run_supervisor.py:
//
//   clang++ -std=c++17 -Isrc/runtime tests/rgds_run_supervisor_test.cpp -o build/host/rgds_run_supervisor_test
//   build/host/rgds_run_supervisor_test <repo root> [name filter]
#include "supervisor.hpp"

#include <atomic>
#include <pthread.h>
#include <regex>
#include <thread>

using namespace rgds::run;
namespace sup = rgds::run::sup;

// ---- a very small test runner ------------------------------------------------------------------------------------

static int failures = 0, checks = 0;
static std::string current;
#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        checks++;                                                                                                      \
        if (!(cond)) {                                                                                                 \
            failures++;                                                                                                \
            std::cerr << "FAIL " << current << " line " << __LINE__ << ": " #cond << std::endl;                        \
        }                                                                                                              \
    } while (0)
#define CHECK_EQ(a, b)                                                                                                 \
    do {                                                                                                               \
        checks++;                                                                                                      \
        auto _a = (a);                                                                                                 \
        auto _b = (b);                                                                                                 \
        if (!(_a == _b)) {                                                                                             \
            failures++;                                                                                                \
            std::cerr << "FAIL " << current << " line " << __LINE__ << ": " #a " == " #b << " (" << _a << " vs " << _b \
                      << ")" << std::endl;                                                                             \
        }                                                                                                              \
    } while (0)

static std::vector<std::pair<std::string, std::function<void()>>>& registry() {
    static std::vector<std::pair<std::string, std::function<void()>>> tests;
    return tests;
}

struct Register {
    Register(const char* name, std::function<void()> f) { registry().emplace_back(name, std::move(f)); }
};

#define TEST(name)                                                                                                     \
    static void name();                                                                                                \
    static Register register_##name(#name, name);                                                                      \
    static void name()

static fs::path ROOT;

static bool contains(const std::string& s, const std::string& part) {
    return s.find(part) != std::string::npos;
}

// ---- fakes -------------------------------------------------------------------------------------------------------

struct FakeState {
    std::optional<int> result;
    long pid = 456;
    std::vector<int> signals;
    std::function<void()> on_terminate;
    std::function<std::optional<int>(double)> on_wait;
};

struct FakeProc : sup::Proc {
    std::shared_ptr<FakeState> s;

    explicit FakeProc(std::shared_ptr<FakeState> state) : s(std::move(state)) {}

    long pid() const override { return s->pid; }

    std::optional<int> poll() override { return s->result; }

    std::optional<int> wait(double timeout = -1) override { return s->on_wait ? s->on_wait(timeout) : s->result; }

    void send_signal(int sig) override { s->signals.push_back(sig); }

    void terminate() override {
        if (s->on_terminate) {
            s->on_terminate();
        } else {
            s->result = 0;
        }
    }

    void kill() override { s->result = -9; }
};

// game_menu tests' Inputs: no devices, the actions the test queues.
struct FakeInputs : MenuInput {
    std::deque<std::string> queued;

    FakeInputs() : MenuInput(std::nullopt, std::nullopt, false) {}

    std::optional<std::string> poll() override {
        if (queued.empty()) {
            return std::nullopt;
        }
        auto next = queued.front();
        queued.pop_front();
        return next;
    }
};

struct FakeHardware : sup::Hardware {
    std::optional<bool> closed = false;
    int sleeps = 0, lid_sleeps = 0;
    bool fail = false;
    std::function<void()> during_sleep;

    explicit FakeHardware(const fs::path& data) : sup::Hardware(data) {}

    std::optional<bool> lid_closed() override { return closed; }

    bool sleep(bool lid, const fs::path&) override {
        (lid ? lid_sleeps : sleeps)++;
        if (during_sleep) {
            during_sleep();
        }
        if (fail) {
            throw LaunchError("fixture suspend failure");
        }
        return true;
    }
};

struct TestMenu : GameMenu {
    std::shared_ptr<FakeState> ui = std::make_shared<FakeState>();
    std::vector<std::string> command;
    Env env;
    int spawned = 0;
    bool spawn_fails = false;
    std::vector<std::vector<std::string>> jobs;
    using GameMenu::GameMenu;

    std::unique_ptr<sup::Proc> spawn_menu(const std::vector<std::string>& c, const Env& e) override {
        if (spawn_fails) {
            throw OsError(EIO, "fixture spawn failure");
        }
        command = c;
        env = e;
        spawned++;
        return std::make_unique<FakeProc>(ui);
    }

    std::unique_ptr<sup::Proc> spawn_job(const std::vector<std::string>& c) override {
        jobs.push_back(c);
        auto state = std::make_shared<FakeState>();
        state->result = 0;
        return std::make_unique<FakeProc>(state);
    }
};

struct TempDir {
    fs::path path;

    TempDir() {
        std::string templ = (fs::temp_directory_path() / "rgds-run-sup-XXXXXX").string();
        std::vector<char> name(templ.begin(), templ.end());
        name.push_back('\0');
        path = ::mkdtemp(name.data());
        path = resolve(path);
    }

    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

static void write(const fs::path& path, const std::string& text) {
    make_dirs(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

static std::string text(const fs::path& path) {
    return read_file(path).value_or("");
}

static Fields fields(const fs::path& path) {
    return read_fields(path);
}

// The game_menu tests' fixture: a DraStic game with its menu open (GameMenuTests.setUp).
struct Fixture {
    TempDir temp;
    fs::path root = temp.path;
    double clock = 100;
    std::shared_ptr<FakeState> child = std::make_shared<FakeState>();
    FakeInputs* inputs = nullptr;
    FakeHardware* hardware = nullptr;
    std::unique_ptr<TestMenu> menu;

    explicit Fixture(bool open = true, const std::string& core = "drastic",
                     Env env = {{"LD_PRELOAD", "old.so"}, {"WAYLAND_DISPLAY", "wayland-0"}},
                     const std::string& data = "data") {
        sup::monotonic_source() = [this] {
            return clock;
        };
        sup::wall_source() = [] {
            return 1700000000.5;
        };
        touch_discovery() = [] {
            return sup::TouchChoice{};
        };
        // The release's shader catalog (shaders.py reads its own release's).
        make_dirs(root / "app/assets/shaders");
        write(root / "app/assets/shaders/catalog.tsv", text(ROOT / "assets/shaders/catalog.tsv"));
        auto in = std::make_unique<FakeInputs>();
        inputs = in.get();
        menu = std::make_unique<TestMenu>(std::make_unique<FakeProc>(child), root / "app", root / data, core,
                                          root / "game.nds", env, std::move(in), false, false);
        auto hw = std::make_unique<FakeHardware>(root / data);
        hardware = hw.get();
        menu->lid = std::make_unique<sup::LidSleep>(root / data, std::move(hw));
        if (open) {
            menu->open();
            write(menu->ready, std::to_string(menu->ui->pid));
        }
    }

    ~Fixture() {
        try {
            menu->close();
        } catch (...) {}
        sup::monotonic_source() = [] {
            return rgds::run::monotonic();
        };
        sup::wall_source() = [] {
            return rgds::run::wall_time();
        };
    }

    void request(const std::string& action, const std::string& token = "1") {
        write_fields(menu->request, OrderedFields{{"token", token}, {"action", action}});
        menu->poll();
    }

    void result(const std::string& state, std::string token = "", bool checkpoint = true) {
        if (token.empty()) {
            token = menu->pending->token;
        }
        if (state == "saved" && checkpoint && menu->pending && token == menu->pending->token) {
            write(menu->checkpoint(), "complete checkpoint");
        }
        write_fields(menu->side(".result"), OrderedFields{{"token", token}, {"state", state}});
        clock += 1;
        menu->poll();
    }

    std::string status(const std::string& key) { return get(fields(menu->status), key); }
};

// ---- game_menu.menu_environment ----------------------------------------------------------------------------------

TEST(touch_discovered_once_without_changing_the_engine_environment) {
    int calls = 0;
    touch_discovery() = [&] {
        calls++;
        return sup::TouchChoice{std::string("/dev/input/event1"), false};
    };
    Env source = {{"WAYLAND_DISPLAY", "wayland-0"}};
    auto result = menu_environment(source);
    CHECK_EQ(calls, 1);
    CHECK_EQ(env_get(result, "RGDS_TOUCH_DEV"), std::string("/dev/input/event1"));
    CHECK(!env_has(source, "RGDS_TOUCH_DEV"));
    calls = 0;
    CHECK_EQ(env_get(menu_environment({{"RGDS_TOUCH_DEV", "/dev/input/event7"}}), "RGDS_TOUCH_DEV"),
             std::string("/dev/input/event7"));
    CHECK_EQ(calls, 0);
    touch_discovery() = [] {
        return sup::TouchChoice{std::string("/dev/input/event1"), true};
    };
    CHECK(!env_has(menu_environment({}), "RGDS_TOUCH_DEV"));
    touch_discovery() = []() -> sup::TouchChoice {
        throw OsError(EIO, "sysfs unavailable");
    };
    CHECK(!env_has(menu_environment({}), "RGDS_TOUCH_DEV"));
}

// ---- GameMenuTests -----------------------------------------------------------------------------------------------

TEST(graphics_status_uses_launched_renderer) {
    Fixture f(false, "rgds-experimental", {{"RGDS_ACTIVE_SCALE", "3"}, {"RGDS_3D_SMOOTH", "1"}});
    f.menu->publish("paused");
    CHECK_EQ(f.status("active_scale"), std::string("3"));
    CHECK_EQ(f.status("active_smooth"), std::string("1"));
}

TEST(open_spawns_the_menu_helper_without_engine_hooks) {
    Fixture f;
    CHECK(std::find(f.menu->command.begin(), f.menu->command.end(), "--game-menu") != f.menu->command.end());
    CHECK(!env_has(f.menu->env, "LD_PRELOAD"));
    CHECK_EQ(env_get(f.menu->env, "RGDS_VOLUME_EXTERNAL"), std::string("1"));
    CHECK_EQ(f.menu->command[0], (f.root / "app/bin/rgds-launcher").string());
    CHECK_EQ(f.menu->command.back(), std::string("nds")); // --game-system
}

TEST(reset_state_saves_before_requesting_fresh_restart) {
    Fixture f;
    f.request("reset-state");
    CHECK(f.menu->restart);
    CHECK(f.menu->reset_state);
    CHECK_EQ(f.menu->pending->action, std::string("save-quit"));
    f.result("save-failed");
    CHECK(!f.menu->restart);
    CHECK(!f.menu->reset_state);
    CHECK(!f.child->result);
    f.request("resume", "2");
    CHECK(!f.menu->restart);
}

TEST(slot_load_captures_current_progress_before_loading) {
    Fixture f;
    auto vault = f.menu->vault();
    write(vault.canonical, "old slot");
    vault.store(0, false, std::nullopt);
    f.request("slot-load:0");
    CHECK_EQ(f.menu->pending->action, std::string("save"));
    f.result("saved");
    CHECK_EQ(f.menu->pending->action, std::string("load"));
    CHECK_EQ(text(vault.canonical), std::string("old slot"));
    auto catalog = vault.catalog();
    CHECK_EQ(text(vault.checked(catalog.find("undo_load"))), std::string("complete checkpoint"));
    f.result("loaded");
    CHECK(!f.menu->pending);
}

// A save point as the 3DS engine writes one with updates or mods (ctr_content.hpp, state_text).
static std::string ctr_state(const std::string& id) {
    const std::string content = "rgds-content\t1\ntitle\t0004000000030700\nid\t" + id + "\n";
    const auto size = uint32_t(content.size());
    std::string length;
    for (int i = 0; i < 4; i++) {
        length += char(size >> (8 * i));
    }
    return "machine " + id + content + length + "T3DSCONT";
}

struct CtrFixture : Fixture {
    const std::string mine = ctr_state("0123456789abcdef"), other = ctr_state("fedcba9876543210");

    CtrFixture() : Fixture(false, "rgds-play", {}) {
        menu->rom.replace_extension(".3ds");
        menu->running_content.recorded = "0123456789abcdef";
        menu->open();
        write(menu->ready, std::to_string(menu->ui->pid));
    }
};

TEST(slot_with_other_updates_or_mods_touches_nothing) {
    CtrFixture f;
    auto vault = f.menu->vault();
    write(vault.canonical, f.other);
    vault.store(0, false, std::nullopt);
    write(vault.canonical, f.mine);
    vault.store(1, false, std::nullopt);
    const auto before = sup::sha256_file(vault.canonical);
    const auto control = text(f.menu->control);
    f.request("slot-load:0");
    CHECK(!f.menu->pending);
    CHECK(contains(f.status("message"), "other updates or mods"));
    CHECK_EQ(text(f.menu->control), control);
    CHECK_EQ(sup::sha256_file(vault.canonical), before);
    // the same content loads, and undoing that load is checked too
    f.request("slot-load:1", "2");
    CHECK_EQ(f.menu->pending->action, std::string("save"));
    f.result("save-failed");
    write(vault.canonical, f.other);
    vault.stage_load(1); // the point it replaced was of other content
    f.request("slot-undo-load", "3");
    CHECK(!f.menu->pending);
    CHECK(contains(f.status("message"), "other updates or mods"));
    CHECK_EQ(sup::sha256_file(vault.canonical), before);
}

TEST(slot_the_engine_refuses_gives_the_save_point_back) {
    CtrFixture f;
    auto vault = f.menu->vault();
    write(vault.canonical, f.mine);
    vault.store(0, false, std::nullopt);
    f.request("slot-load:0");
    f.result("saved"); // "complete checkpoint"
    CHECK_EQ(f.menu->pending->action, std::string("load"));
    CHECK_EQ(text(vault.canonical), f.mine);
    f.result("load-content");
    CHECK(!f.menu->pending);
    CHECK_EQ(text(vault.canonical), std::string("complete checkpoint"));
    CHECK(contains(f.status("message"), "Your game goes on"));
    // an ordinary load refused the same way leaves the file alone
    f.request("load", "2");
    f.result("load-content");
    CHECK_EQ(text(vault.canonical), std::string("complete checkpoint"));
}

TEST(answers_an_engine_does_not_know_and_speed_while_playing_together) {
    Fixture f;
    f.request("save");
    f.result("unknown");
    CHECK(!f.menu->pending);
    CHECK(contains(f.status("message"), "did not finish"));
    f.request("fast-forward", "2");
    f.result("fast-forward-unavailable");
    CHECK(contains(f.status("message"), "unavailable for this emulator"));
    write(f.menu->side(".net"), "live=1\n");
    f.request("fast-forward", "3");
    f.result("fast-forward-unavailable");
    CHECK_EQ(f.status("message"), std::string("Fast-forward is off while you play together."));
}

static void memory_left(Fixture& f, long mib) {
    f.menu->proc = f.root / "proc";
    write(f.root / "proc/meminfo", "MemTotal: 900000 kB\nMemAvailable: " + std::to_string(mib * 1024) + " kB\n");
}

static void seconds(Fixture& f, double length) {
    for (const double end = f.clock + length; f.clock < end;) {
        f.clock += .25;
        f.menu->poll();
    }
}

TEST(low_memory_saves_and_closes_the_game) {
    Fixture f(false, "rgds-play");
    memory_left(f, 100);
    seconds(f, 15);
    CHECK(!f.menu->pending); // a game that has only just started
    seconds(f, 7);
    CHECK(f.menu->menu && f.menu->pending);
    CHECK_EQ(f.menu->pending->action, std::string("save-quit"));
    CHECK_EQ(f.status("message"), std::string("Memory is low. Saving your game…"));
    write(f.menu->ready, std::to_string(f.menu->ui->pid));
    seconds(f, 20);
    CHECK(f.menu->pending); // longer than an ordinary save may take
    f.result("saved");
    CHECK(!f.menu->closed_for_memory());
    f.child->result = 0;
    CHECK(f.menu->closed_for_memory());
}

TEST(low_memory_save_that_fails_lets_the_game_go_on) {
    Fixture f(false, "rgds-play");
    memory_left(f, 100);
    seconds(f, 22);
    write(f.menu->ready, std::to_string(f.menu->ui->pid));
    f.result("save-failed");
    CHECK(!f.menu->pending && !f.child->result);
    CHECK_EQ(f.status("message"), std::string("Memory is low. Save in the game now."));
    seconds(f, 30);
    CHECK(!f.menu->pending); // not again at once
    f.menu->close_menu();
    seconds(f, 32);
    CHECK(!f.menu->menu && !f.menu->pending); // nor later, unless much less is left
    memory_left(f, 45);
    seconds(f, 5);
    CHECK(f.menu->pending);
    f.child->result = 0;
    CHECK(!f.menu->closed_for_memory());
}

TEST(low_memory_never_closes_a_game_without_save_points) {
    Fixture f(false, "rgds-play", {{"RGDS_NO_CHECKPOINTS", "1"}});
    memory_left(f, 100);
    seconds(f, 22);
    CHECK(f.menu->menu && !f.menu->pending);
    CHECK_EQ(f.status("message"), std::string("Memory is low. Save in the game now."));
    f.menu->close_menu();
    const auto opens = [&](double length) { // the fixture's menu helper has ended: it closes again at once
        bool opened = false;
        for (double t = 0; t < length; t += .25) {
            seconds(f, .25);
            opened = opened || f.menu->menu;
        }
        return opened;
    };
    CHECK(!opens(200)); // told once, however long it stays low
    memory_left(f, 300);
    CHECK(!opens(5));
    memory_left(f, 100);
    CHECK(opens(5));
}

TEST(low_memory_saves_without_a_menu_when_there_is_no_room_for_one) {
    Fixture f(false, "rgds-play", {{"RGDS_CONTROL_FILE", "x"}}); // the menu waits for a picture of the game first
    memory_left(f, 100);
    f.menu->spawn_fails = true;
    seconds(f, 22);
    CHECK(!f.menu->menu && f.menu->pending && f.menu->pending->quick);
    f.result("save-failed");
    CHECK(!f.menu->pending); // Home and the menu work again
}

TEST(plenty_of_memory_asks_for_nothing) {
    Fixture f(false, "rgds-play");
    memory_left(f, 200);
    seconds(f, 120);
    CHECK(!f.menu->menu && !f.menu->pending);
}

TEST(slot_overwrite_requires_confirmation_and_failed_save_preserves_slot) {
    Fixture f;
    auto vault = f.menu->vault();
    write(vault.canonical, "old slot");
    vault.store(0, false, std::nullopt);
    f.request("slot-save:0");
    CHECK(!f.menu->pending);
    CHECK(contains(f.status("message"), "Confirm"));
    f.request("slot-save:0:yes", "2");
    f.result("save-failed");
    auto catalog = vault.catalog();
    CHECK_EQ(text(vault.checked(catalog.find("slots")->find("0"))), std::string("old slot"));
}

TEST(slot_save_stores_the_checkpoint_with_its_backdrop_and_undo) {
    Fixture f;
    write(f.menu->folder / "menu-background.bmp", "BMfixture");
    f.request("slot-save:2");
    f.result("saved");
    auto vault = f.menu->vault();
    auto catalog = vault.catalog();
    auto row = catalog.find("slots")->find("2");
    CHECK(row != nullptr);
    CHECK_EQ(text(vault.checked(row)), std::string("complete checkpoint"));
    CHECK_EQ(text(vault.root / "objects" / row->string_or("object") / "preview.bmp"), std::string("BMfixture"));
    CHECK_EQ(get(fields(vault.root / "index.ini"), "undo"), std::string("1"));
    CHECK_EQ(f.status("message"), std::string("Checkpoint saved."));
    f.request("slot-undo", "3");
    CHECK(vault.catalog().find("slots")->find("2") == nullptr);
    CHECK_EQ(f.status("message"), std::string("Slot change undone."));
}

TEST(resume_clears_pause_and_discards_queued_input) {
    Fixture f;
    CHECK(f.child->signals == std::vector<int>{SIGSTOP});
    CHECK(path_exists(f.menu->block));
    f.request("resume");
    CHECK_EQ(f.child->signals.back(), SIGCONT);
    CHECK(!path_exists(f.menu->block));
    CHECK(path_exists(f.menu->side(".resume")));
}

TEST(engine_resumes_before_ui_teardown_with_input_blocked_until_done) {
    Fixture f;
    auto resume_file = f.menu->side(".resume");
    f.menu->environment["RGDS_LAUNCH_PROFILE"] = "1";
    std::vector<std::string> steps;
    f.menu->ui->on_terminate = [&] {
        CHECK(!f.menu->paused);
        CHECK_EQ(f.child->signals.back(), SIGCONT);
        CHECK(path_exists(f.menu->block));
        CHECK(!path_exists(resume_file));
        steps.push_back("terminate");
    };
    f.menu->ui->on_wait = [&](double timeout) -> std::optional<int> {
        CHECK_EQ(timeout, 2.0);
        CHECK(path_exists(f.menu->block));
        CHECK(path_exists(f.menu->ready));
        steps.push_back("wait");
        f.menu->ui->result = 0;
        return 0;
    };
    std::ostringstream captured;
    auto* old = std::cout.rdbuf(captured.rdbuf());
    f.menu->close_menu();
    std::cout.rdbuf(old);
    CHECK((steps == std::vector<std::string>{"terminate", "wait"}));
    CHECK(!path_exists(f.menu->block));
    CHECK(!path_exists(f.menu->ready));
    CHECK(path_exists(resume_file));
    auto record = json_parse(captured.str());
    CHECK_EQ(record.string_or("type"), std::string("rgds-menu-close-profile"));
    CHECK(!record.find("killed")->boolean());
    CHECK_EQ(record.find("exit_code")->integer(), 0LL);
    CHECK(record.find("resumed_monotonic")->number() <= record.find("terminated_monotonic")->number());
}

TEST(ui_teardown_timeout_is_bounded_and_reported) {
    Fixture f;
    f.menu->ui->on_terminate = [] {
    };
    f.menu->ui->on_wait = [&](double timeout) -> std::optional<int> {
        CHECK(!f.menu->paused);
        CHECK(path_exists(f.menu->block));
        if (timeout >= 0) {
            return std::nullopt;
        }
        return f.menu->ui->result;
    };
    std::ostringstream captured;
    auto* old = std::cerr.rdbuf(captured.rdbuf());
    f.menu->close_menu();
    std::cerr.rdbuf(old);
    CHECK_EQ(f.menu->ui->result.value_or(0), -9);
    CHECK(contains(captured.str(), "did not exit within 2 seconds"));
    CHECK(!path_exists(f.menu->block));
    CHECK(path_exists(f.menu->side(".resume")));
}

TEST(failed_menu_creation_resumes_before_unblocking) {
    Fixture f;
    f.menu->close_menu();
    unlink_missing_ok(f.menu->side(".resume"));
    f.menu->spawn_fails = true;
    bool raised = false;
    try {
        f.menu->open();
    } catch (const OsError& e) {
        raised = contains(e.what(), "fixture spawn failure");
    }
    CHECK(raised);
    CHECK(!f.menu->paused);
    CHECK(!f.menu->menu);
    CHECK(!path_exists(f.menu->block));
    CHECK(path_exists(f.menu->side(".resume")));
}

TEST(helper_exit_before_presentation_is_reported_and_restores_game) {
    Fixture f;
    unlink_missing_ok(f.menu->ready);
    f.menu->ui->result = 0;
    std::ostringstream captured;
    auto* old = std::cerr.rdbuf(captured.rdbuf());
    f.menu->poll();
    std::cerr.rdbuf(old);
    CHECK(contains(captured.str(), "exited with code 0; presented=0"));
    CHECK(!f.menu->menu);
    CHECK(!f.menu->paused);
}

TEST(paused_menu_uses_own_windows_and_has_a_first_frame_deadline) {
    Fixture f;
    f.menu->close_menu();
    f.menu->ui->result.reset();
    auto overlay = f.root / "overlay.frame";
    std::string header;
    for (uint32_t v : {0x52474453u, 1u, 640u, 480u, 1u, 1u, 1u}) {
        sup::put32(header, v);
    }
    write(overlay, header);
    f.menu->overlay_path = overlay;
    f.menu->environment["RGDS_OVERLAY_FILE"] = overlay.string();
    f.menu->open();
    CHECK(!env_has(f.menu->env, "RGDS_OVERLAY_FILE"));
    CHECK_EQ(env_get(f.menu->env, "RGDS_MENU_READY_FILE"), f.menu->ready.string());
    CHECK(f.menu->paused);
    write(f.menu->ready, "123");
    f.clock += 6;
    std::ostringstream captured;
    auto* old = std::cerr.rdbuf(captured.rdbuf());
    f.menu->poll();
    std::cerr.rdbuf(old);
    CHECK(!f.menu->menu);
    CHECK(!f.menu->paused);
    CHECK(!path_exists(f.menu->block));
    CHECK(contains(f.status("message"), "did not render"));
}

TEST(presented_paused_menu_survives_without_engine_overlay_ack) {
    Fixture f;
    f.menu->overlay_path = f.root / "no-shared-frame";
    f.clock += 6;
    f.menu->poll();
    CHECK(f.menu->direct_ready);
    CHECK(f.menu->menu != nullptr);
    CHECK(f.menu->paused);
}

TEST(independent_menu_preserves_hardware_mode_and_display_names) {
    Fixture f;
    f.menu->close_menu();
    f.menu->environment["RGDS_SESSION_PLATFORM"] = "independent";
    f.menu->environment["RGDS_TOP_DISPLAY"] = "DSI-2";
    f.menu->environment["RGDS_BOTTOM_DISPLAY"] = "DSI-1";
    f.menu->environment["RGDS_LID_WAKEUP"] = "/sys/devices/lid/power/wakeup";
    f.menu->environment["SDL_RENDER_DRIVER"] = "opengles2";
    f.menu->open();
    auto& c = f.menu->command;
    CHECK_EQ(env_get(f.menu->env, "RGDS_SESSION_PLATFORM"), std::string("independent"));
    CHECK_EQ(env_get(f.menu->env, "RGDS_LID_WAKEUP"), std::string("/sys/devices/lid/power/wakeup"));
    CHECK_EQ(env_get(f.menu->env, "SDL_RENDER_DRIVER"), std::string("opengles2"));
    CHECK_EQ(*(std::find(c.begin(), c.end(), "--top-display") + 1), std::string("DSI-2"));
    CHECK_EQ(*(std::find(c.begin(), c.end(), "--bottom-display") + 1), std::string("DSI-1"));
}

TEST(mapped_speed_does_not_open_a_menu_or_hold_a_command) {
    Fixture f;
    f.menu->close_menu();
    f.inputs->queued.push_back("fast-forward-off");
    f.menu->poll();
    CHECK(!f.menu->menu);
    CHECK(!f.menu->pending);
    CHECK_EQ(get(fields(f.menu->side(".speed-request")), "action"), std::string("fast-forward-off"));
}

TEST(checkpoint_button_saves_without_a_menu_and_home_waits_for_it) {
    Fixture f;
    f.menu->close_menu();
    f.menu->paused = false;
    f.menu->core = "dsperate";
    f.inputs->queued.push_back("save-state");
    f.menu->poll();
    CHECK(!f.menu->menu);
    CHECK(f.menu->pending.has_value());
    CHECK_EQ(f.menu->pending->action, std::string("quick-save"));
    const auto token = f.menu->pending->token;
    f.inputs->queued.push_back("home");
    f.menu->poll();
    CHECK(!f.menu->menu);
    CHECK_EQ(f.menu->pending->action, std::string("quick-save"));
    f.result("saved", token);
    CHECK(f.menu->menu);
    CHECK_EQ(f.menu->pending->action, std::string("save-quit"));
}

TEST(saved_acknowledgement_pauses_again_and_stale_ack_is_ignored) {
    Fixture f;
    f.request("save");
    CHECK_EQ(f.child->signals.back(), SIGCONT);
    f.result("saved", "another-command");
    CHECK(f.menu->pending.has_value());
    CHECK(!f.menu->has_checkpoint());
    f.result("saved");
    CHECK(!f.menu->pending);
    CHECK_EQ(f.child->signals.back(), SIGSTOP);
    CHECK_EQ(f.status("message"), std::string("Checkpoint saved."));
    CHECK(contains(text(f.menu->control), " save\n"));
}

TEST(saved_quit_ack_without_checkpoint_keeps_engine_and_menu) {
    Fixture f;
    f.request("quit");
    f.result("saved", "", false);
    CHECK(!f.menu->pending);
    CHECK(!f.child->result);
    CHECK(f.menu->menu != nullptr);
    CHECK(path_exists(f.menu->block));
    CHECK_EQ(f.status("state"), std::string("error"));
    CHECK(contains(f.status("message"), "Could not save"));
}

TEST(return_home_waits_for_actual_engine_exit_after_saving) {
    Fixture f;
    f.request("quit");
    f.result("saved");
    CHECK_EQ(f.status("state"), std::string("busy"));
    CHECK(f.menu->menu != nullptr);
    f.child->result = 0;
    f.menu->poll();
    CHECK_EQ(f.status("state"), std::string("home"));
    CHECK(!f.menu->menu);
    CHECK(!path_exists(f.menu->block));
}

TEST(save_timeout_preserves_previous_checkpoint_and_allows_retry) {
    Fixture f;
    write(f.menu->checkpoint(), "old");
    f.request("quit");
    f.result("save-timeout");
    CHECK_EQ(text(f.menu->checkpoint()), std::string("old"));
    CHECK_EQ(f.status("state"), std::string("error"));
    CHECK(!f.child->result);
    f.request("quit", "retry");
    CHECK(f.menu->pending.has_value());
}

TEST(a_hung_engine_gets_a_visible_error_and_an_exit_route) {
    Fixture f;
    f.request("quit");
    f.clock += 13;
    f.menu->poll();
    CHECK_EQ(f.status("state"), std::string("error"));
    CHECK(!f.child->result);
    f.request("force-quit", "exit");
    CHECK_EQ(f.child->result.value_or(-1), 0);
    CHECK_EQ(f.status("state"), std::string("home"));
}

TEST(load_requires_a_checkpoint_and_reports_dispatch_honestly) {
    Fixture f;
    f.request("load");
    CHECK(!f.menu->pending);
    CHECK(contains(f.status("message"), "No checkpoint"));
    write(f.menu->checkpoint(), "state");
    f.request("load", "load");
    f.result("load-dispatched");
    CHECK(contains(f.status("message"), "Load requested"));
}

TEST(menu_time_is_excluded_and_ui_failure_resumes_owned_engine) {
    Fixture f;
    f.clock += 30;
    CHECK_EQ(f.menu->played_seconds(), 0LL);
    f.menu->ui->result = 1;
    f.menu->poll();
    CHECK(!f.menu->paused);
    f.clock += 10;
    CHECK_EQ(f.menu->played_seconds(), 10LL);
}

TEST(live_overlay_blocks_input_without_stopping_the_engine) {
    Fixture f(true, "drastic", {{"RGDS_MENU_LIVE", "1"}}, "live");
    CHECK(f.child->signals.empty());
    CHECK(path_exists(f.menu->block));
    CHECK_EQ(env_get(f.menu->env, "RGDS_MENU_LIVE"), std::string("1"));
    CHECK_EQ(f.status("live"), std::string("1"));
}

TEST(fps_setting_persists_only_after_acknowledgement) {
    Fixture f;
    for (auto core : {"drastic", "dsperate", "nnddss"}) {
        f.menu->core = core;
        f.request("fps:1", std::string("fps-") + core);
        CHECK_EQ(f.menu->pending->action, std::string("fps:1"));
        f.result("fps-on");
        CHECK_EQ(get(fields(f.menu->data / "performance.ini"), "fps"), std::string("1"));
    }
    f.menu->send("graphics:3:2:0");
    CHECK(!f.menu->pending);
}

TEST(automatic_resolution_is_saved_as_a_choice_and_shown_as_the_scale_it_is_on) {
    Fixture f(true, "rgds-experimental", {{"RGDS_ACTIVE_SCALE", "2"}, {"RGDS_3D_SMOOTH", "1"}});
    f.request("graphics:0:1:0");
    CHECK_EQ(f.menu->pending->action, std::string("graphics:0:1:0"));
    CHECK(!f.menu->restart); // the high-resolution engine runs already
    const auto scale = fs::path(f.menu->control.string() + ".scale");
    std::ofstream(scale) << "25\n";
    f.result("graphics-applied");
    CHECK_EQ(get(fields(f.menu->player / "library" / game_key(f.menu->rom) / "game.ini"), "rgds_scale"),
             std::string("0"));
    CHECK_EQ(f.status("active_scale"), std::string("25"));
    std::ofstream(scale) << "0\n"; // no resolution
    f.menu->publish("ready");
    CHECK_EQ(f.status("active_scale"), std::string("25"));
}

TEST(live_graphics_persists_only_after_success) {
    Fixture f(true, "rgds-experimental", {{"RGDS_ACTIVE_SCALE", "2"}, {"RGDS_3D_SMOOTH", "1"}});
    f.request("graphics:3:0:1");
    CHECK_EQ(f.menu->pending->action, std::string("graphics:3:0:1"));
    auto game = f.menu->player / "library" / game_key(f.menu->rom) / "game.ini";
    CHECK(!path_exists(game));
    f.result("graphics-applied");
    auto g = fields(game);
    CHECK_EQ(get(g, "rgds_scale"), std::string("3"));
    CHECK_EQ(get(g, "rgds_smooth"), std::string("0"));
    CHECK_EQ(get(g, "frameskip"), std::string("1"));
    CHECK_EQ(f.status("active_scale"), std::string("3"));
    CHECK(!f.child->result);
    CHECK(!f.menu->restart);
}

TEST(live_2d_filter_persists_and_rejects_malformed) {
    Fixture f(true, "rgds-experimental");
    f.request("filter2d:9");
    CHECK(!f.menu->pending);
    CHECK(contains(f.status("message"), "Invalid DSCore 2D filter"));
    f.request("filter2d:4", "2");
    f.result("filter2d-applied");
    CHECK_EQ(get(fields(f.menu->player / "library" / game_key(f.menu->rom) / "game.ini"), "rgds_2d"), std::string("4"));
    CHECK_EQ(f.status("active_filter2d"), std::string("4"));
    f.menu->core = "drastic";
    f.request("filter2d:1", "3");
    CHECK(!f.menu->pending);
}

TEST(cheats_need_dscore_and_a_valid_shape) {
    Fixture f;
    f.request("cheat:1:1");
    CHECK(!f.menu->pending);
    CHECK(contains(f.status("message"), "Cheats are available"));
    f.menu->core = "rgds-experimental";
    f.request("cheat:x:1", "2");
    CHECK(contains(f.status("message"), "Invalid cheat request"));
    f.request("cheat:3:1", "3");
    CHECK_EQ(f.menu->pending->action, std::string("cheat:3:1"));
    CHECK_EQ(f.status("message"), std::string("Applying cheat…"));
    f.result("cheat-on");
    CHECK_EQ(f.status("message"), std::string("Cheat enabled."));
}

TEST(online_play_switches_live_or_relaunches) {
    Fixture f(true, "rgds-experimental");
    f.request("online:2");
    CHECK_EQ(f.menu->pending->action, std::string("online:2"));
    f.result("online-applied");
    CHECK(contains(f.status("message"), "WiiLink WFC"));
    f.request("online:1", "2");
    f.result("online-unavailable");
    CHECK(f.menu->restart);
    CHECK(f.menu->restart_same_core);
    CHECK_EQ(f.menu->pending->action, std::string("save-quit"));
    CHECK(contains(f.status("message"), "change online play"));
}

TEST(crossing_native_and_high_resolution_saves_and_restarts) {
    Fixture f(true, "rgds-experimental", {{"RGDS_ACTIVE_SCALE", "1"}});
    f.request("graphics:2:1:0");
    CHECK(f.menu->restart);
    CHECK(f.menu->restart_same_core);
    CHECK_EQ(f.menu->pending->action, std::string("save-quit"));
    CHECK_EQ(get(fields(f.menu->player / "library" / game_key(f.menu->rom) / "game.ini"), "rgds_scale"),
             std::string("2"));
}

TEST(snes_four_three_is_saved_after_confirmation) {
    Fixture f(true, "rgds-play");
    f.menu->rom.replace_extension(".sfc");
    auto path = sup::play_ini(f.menu->player, f.menu->rom);
    f.request("play-graphics:3:0:off", "four-three");
    CHECK(f.menu->pending);
    CHECK(!fs::exists(path));
    f.result("play-graphics-applied");
    CHECK_EQ(get(fields(path), "fit"), std::string("4:3"));
}

TEST(internal_resolution_is_live_and_saved_after_confirmation) {
    Fixture f(true, "rgds-play");
    auto path = sup::play_ini(f.menu->player, f.menu->rom);
    std::string previous;
    std::vector<std::string> choices(tanuki::scales.begin(), tanuki::scales.end());
    choices.push_back("auto");
    for (const auto& value : choices) {
        auto action = "play-scale:" + value;
        f.request(action, action);
        CHECK(f.menu->pending && !f.menu->restart);
        CHECK_EQ(f.menu->pending->action, action);
        CHECK_EQ(get(fields(path), "scale"), previous);
        f.result("play-graphics-applied");
        previous = value;
        CHECK_EQ(get(fields(path), "scale"), previous);
    }
    f.request("play-scale:1.5", "failed");
    f.result("play-graphics-failed");
    CHECK_EQ(get(fields(path), "scale"), previous);
    f.request("play-scale:1.6", "invalid");
    CHECK(contains(f.status("message"), "Invalid resolution"));
}

TEST(speed_acknowledgement_and_restart_intent) {
    Fixture f;
    f.menu->core = "dsperate";
    f.request("fast-forward");
    f.result("fast-forward-on");
    CHECK_EQ(f.status("fast_forward"), std::string("1"));
    f.request("restart", "restart");
    CHECK(f.menu->restart);
    f.result("saved");
    CHECK_EQ(f.status("state"), std::string("busy"));
    f.child->result = 0;
    f.menu->poll();
    CHECK_EQ(f.status("state"), std::string("home"));
}

TEST(shader_replies) {
    Fixture f;
    f.menu->core = "dsperate";
    f.request("shader:1");
    f.result("shader-restart-required");
    CHECK(!f.menu->pending);
    CHECK_EQ(f.status("state"), std::string("paused"));
    CHECK(contains(f.status("message"), "Restart this game"));
    f.request("shader:999", "2");
    CHECK(contains(f.status("message"), "This shader is unavailable"));
}

TEST(live_shader_reply_keeps_engine_and_menu_running) {
    Fixture f;
    f.menu->live = true;
    f.menu->core = "dsperate";
    f.request("shader:1", "shader-1");
    CHECK_EQ(f.status("request_token"), std::string("shader-1"));
    auto before = f.child->signals;
    f.result("shader-applied");
    CHECK(!f.menu->pending);
    CHECK(contains(f.status("message"), "Shader applied"));
    CHECK(f.menu->menu != nullptr);
    CHECK(f.child->signals == before);
}

TEST(pending_save_cannot_be_replaced_by_a_second_action) {
    Fixture f;
    f.request("save", "save-1");
    auto control = text(f.menu->control);
    f.request("quit", "extra-tap");
    CHECK_EQ(text(f.menu->control), control);
    CHECK_EQ(f.menu->pending->action, std::string("save"));
    f.result("saved");
    CHECK(!f.child->result);
}

TEST(restart_requires_a_checkpoint_even_with_auto_save_off) {
    Fixture f;
    write_fields(f.menu->data / "preferences.ini", OrderedFields{{"auto_save", "0"}});
    f.request("restart");
    CHECK_EQ(f.menu->pending->action, std::string("save-quit"));
    CHECK(ends_with(text(f.menu->control), " save-quit\n"));
    CHECK(contains(f.status("message"), "before restarting"));
    f.result("save-timeout");
    CHECK_EQ(f.status("state"), std::string("error"));
    f.request("quit", "retry");
    CHECK_EQ(f.menu->pending->action, std::string("save-quit"));
    f.result("saved");
    CHECK(f.menu->pending.has_value());
    f.child->result = 0;
    f.menu->poll();
    CHECK(f.menu->restart);
}

TEST(quit_with_auto_save_says_it_saves) {
    Fixture f;
    f.request("quit");
    CHECK_EQ(f.status("message"), std::string("Saving before returning home…"));
    Fixture g;
    write_fields(g.menu->data / "preferences.ini", OrderedFields{{"auto_save", "0"}});
    g.request("quit");
    CHECK_EQ(g.status("message"), std::string("Returning home…"));
}

static void flash(Fixture& f) {
    f.menu->rom = f.root / "roms/flash/Swords And Sandals.swf";
    f.menu->can_park = true;
}

TEST(return_home_parks_a_flash_game) {
    Fixture f;
    flash(f);
    f.request("quit");
    CHECK_EQ(f.menu->pending->action, std::string("park"));
    CHECK(ends_with(text(f.menu->control), " park\n"));
    CHECK(contains(f.status("message"), "Returning home"));
    f.result("parked");
    CHECK(f.menu->parked);
    CHECK(!f.menu->pending);
    CHECK(!f.child->result);
}

TEST(a_parked_game_keeps_its_menu_files) {
    Fixture f(true, "rgds-play", {{"RGDS_OVERLAY_FILE", ""}});
    auto overlay = f.root / "overlay.frame", stats = f.root / "overlay.frame.stats";
    write(overlay, "frame");
    write(stats, "fps=60\n");
    f.menu->overlay_path = overlay;
    f.menu->stats_path = stats;
    flash(f);
    f.request("quit");
    f.result("parked");
    f.menu->close();
    CHECK(path_exists(overlay));
    CHECK(path_exists(stats));
    CHECK_EQ(get(fields(f.menu->data / "logs/rgds-play-performance.ini"), "fps"), std::string("60"));
}

TEST(a_player_that_cannot_park_or_never_answers_ends_the_game) {
    Fixture f;
    flash(f);
    f.request("quit");
    f.result("park-unavailable");
    CHECK_EQ(f.menu->pending->action, std::string("quit-discard"));
    CHECK(!f.menu->can_park);
    Fixture g;
    flash(g);
    g.request("quit");
    g.clock += 4;
    g.menu->poll();
    CHECK_EQ(g.menu->pending->action, std::string("quit-discard"));
}

TEST(a_restart_or_a_power_off_never_parks) {
    Fixture f;
    flash(f);
    f.request("restart");
    CHECK_EQ(f.menu->pending->action, std::string("quit-discard"));
    Fixture g;
    flash(g);
    auto request = g.root / "poweroff-requested";
    auto saved = POWEROFF_REQUEST();
    POWEROFF_REQUEST() = request;
    write(request, "");
    g.request("quit");
    CHECK_EQ(g.menu->pending->action, std::string("quit-discard"));
    POWEROFF_REQUEST() = saved;
}

TEST(missing_render_ack_restores_controls) {
    Fixture f(true, "drastic", {{"RGDS_MENU_LIVE", "1"}}, "live");
    f.menu->overlay_path = f.root / "overlay.frame";
    write(*f.menu->overlay_path, std::string(28, '\0'));
    f.clock += 4;
    f.menu->poll();
    CHECK(!f.menu->menu);
    CHECK(contains(f.status("message"), "overlay did not render"));
}

TEST(duplicate_input_paths_do_not_immediately_close_a_new_menu) {
    Fixture f;
    f.menu->close_menu();
    f.menu->ui->result.reset();
    f.clock += .3;
    f.inputs->queued.push_back("menu");
    f.menu->poll();
    CHECK(f.menu->menu != nullptr);
    CHECK(f.menu->switcher_requested);
    int view = f.menu->view_request;
    write(f.menu->trigger, "");
    f.clock += .1;
    f.menu->poll();
    CHECK_EQ(f.menu->view_request, view);
    CHECK(f.menu->menu != nullptr);
}

TEST(home_shortcut_opens_the_menu_and_saves_before_returning_home) {
    Fixture f;
    f.menu->close_menu();
    f.menu->ui->result.reset();
    f.inputs->queued.push_back("home");
    f.menu->poll();
    CHECK(f.menu->menu != nullptr);
    CHECK_EQ(f.menu->pending->action, std::string("save-quit"));
    CHECK_EQ(f.status("message"), std::string("Saving before returning home…"));
    f.result("saved");
    f.child->result = 0;
    f.menu->poll();
    CHECK_EQ(f.status("state"), std::string("home"));
}

TEST(the_bridge_home_trigger_file_is_the_same_as_the_key) {
    Fixture f;
    f.menu->close_menu();
    f.menu->ui->result.reset();
    write(f.menu->home_trigger, "");
    f.menu->poll();
    CHECK(!path_exists(f.menu->home_trigger));
    CHECK_EQ(f.menu->pending->action, std::string("save-quit"));
}

TEST(game_menu_key_opens_the_menu_on_the_game_page) {
    Fixture f;
    f.menu->close_menu();
    f.menu->ui->result.reset();
    f.inputs->queued.push_back("game-menu");
    f.menu->poll();
    CHECK(f.menu->menu != nullptr);
    CHECK(!f.menu->switcher_requested);
    f.inputs->queued.push_back("game-menu");
    f.menu->poll();
    CHECK_EQ(f.menu->view_request, 1);
    CHECK_EQ(f.status("view"), std::string("game-menu"));
}

TEST(switcher_lists_the_library_and_switches_after_a_checkpoint) {
    Fixture f(false);
    auto other = f.root / "games/Other.gba";
    write(other, "gba");
    write(f.root / "game.nds", "nds");
    write_fields(f.menu->folder / "switcher-library.ini",
                 OrderedFields{{"game_0_rom", other.string()},
                               {"game_0_title", "Other"},
                               {"game_1_rom", (f.root / "missing.gba").string()}});
    f.menu->open();
    write(f.menu->ready, std::to_string(f.menu->ui->pid));
    auto listed = fields(f.menu->folder / "game-switcher.ini");
    CHECK_EQ(get(listed, "count"), std::string("2"));
    CHECK_EQ(get(listed, "game_1_title"), std::string("Other"));
    f.request("switch:1");
    CHECK(f.menu->switch_target.has_value());
    CHECK_EQ(f.menu->switch_target->core, std::string("rgds-play"));
    CHECK_EQ(f.status("message"), std::string("Saving before switching games…"));
    f.result("saved");
    f.child->result = 0;
    auto done = f.menu->completed_switch();
    CHECK(done.has_value());
    CHECK_EQ(done->rom.string(), resolve(other).string());
    f.request("switch:7", "2");
}

TEST(screenshot_chord_asks_the_bridge_for_a_frame_and_saves_it_off_the_loop) {
    Fixture f(false, "rgds-experimental", {{"RGDS_CONTROL_FILE", "set"}});
    f.inputs->queued.push_back("screenshot");
    f.menu->poll();
    CHECK(starts_with(text(f.menu->side(".capture")), "shot-"));
    CHECK(f.menu->shot_deadline.has_value());
    write(f.menu->side(".capture-combined.bmp"), "BMcombined");
    f.menu->poll();
    CHECK(!f.menu->shot_deadline);
    CHECK(!path_exists(f.menu->side(".capture")));
    CHECK_EQ(f.menu->jobs.size(), size_t(1));
    CHECK(path_exists(f.menu->folder / "screenshot-combined.bmp"));
    CHECK(!path_exists(f.menu->side(".capture-combined.bmp")));
    f.menu->poll(); // the job finished: its captures go
    CHECK(!path_exists(f.menu->folder / "screenshot-combined.bmp"));
}

TEST(screenshot_job_is_rgds_runs_own_helper_when_the_release_has_it) {
    Fixture f(false, "rgds-experimental", {{"RGDS_CONTROL_FILE", "set"}});
    // Without bin/rgds-run: the Python job.
    f.inputs->queued.push_back("screenshot");
    f.menu->poll();
    write(f.menu->side(".capture-combined.bmp"), "BMcombined");
    f.menu->poll();
    CHECK_EQ(f.menu->jobs.size(), size_t(1));
    CHECK_EQ(f.menu->jobs.back()[0], std::string("python3"));
    f.menu->poll();
    // With it: rgds-run screenshots game-shot, the same arguments after the program.
    auto runner = f.root / "app/bin/rgds-run";
    write(runner, "#!/bin/sh\n");
    ::chmod(runner.c_str(), 0755);
    f.clock += 1;
    f.inputs->queued.push_back("screenshot");
    f.menu->poll();
    write(f.menu->side(".capture-combined.bmp"), "BMcombined");
    f.menu->poll();
    CHECK_EQ(f.menu->jobs.size(), size_t(2));
    auto& job = f.menu->jobs.back();
    CHECK_EQ(job.size(), size_t(10));
    CHECK_EQ(job[0], runner.string());
    CHECK_EQ(job[1], std::string("screenshots"));
    CHECK_EQ(job[2], std::string("game-shot"));
    CHECK_EQ(job[3], (f.root / "data").string());
    CHECK_EQ(job[4], std::string(""));
    CHECK_EQ(job[6], (f.menu->folder / "screenshot-combined.bmp").string());
    CHECK_EQ(job[8], std::string("rgds-experimental"));
    CHECK_EQ(job[9], std::string("0"));
}

// The runner's SIGCHLD handler (launch_impl.hpp, a self-pipe) must not cut a helper's output short: poll() and read()
// in run_capture go on after EINTR. A storm of SIGCHLD while amixer-like output trickles in.
static void storm_handler(int) {}

TEST(run_capture_survives_a_storm_of_runner_signals) {
    struct sigaction action{}, before{};
    action.sa_handler = storm_handler; // no SA_RESTART: the worst case
    sigemptyset(&action.sa_mask);
    ::sigaction(SIGCHLD, &action, &before);
    std::atomic<bool> done{false};
    pthread_t me = ::pthread_self();
    std::thread storm([&] {
        while (!done) {
            ::pthread_kill(me, SIGCHLD);
            ::usleep(500);
        }
    });
    auto [code, out] =
        sup::run_capture({"/bin/sh", "-c", "for i in 1 2 3 4 5 6 7 8; do echo line$i; sleep 0.05; done"}, 5);
    done = true;
    storm.join();
    ::sigaction(SIGCHLD, &before, nullptr);
    CHECK_EQ(code, 0);
    CHECK(contains(out, "line1\n") && contains(out, "line8\n"));
}

TEST(screenshot_without_a_frame_saves_nothing) {
    Fixture f(false, "rgds-experimental", {{"RGDS_CONTROL_FILE", "set"}});
    f.inputs->queued.push_back("screenshot");
    f.menu->poll();
    f.clock += .6;
    f.menu->poll(); // a panel gets a whole second (the bridge polls every 100 ms; a busy game drops frames)
    CHECK(f.menu->shot_deadline.has_value());
    f.clock += .5;
    std::ostringstream captured;
    auto* old = std::cerr.rdbuf(captured.rdbuf());
    f.menu->poll();
    std::cerr.rdbuf(old);
    CHECK(contains(captured.str(), "no frame arrived"));
    CHECK(f.menu->jobs.empty());
}

// A w x 2, 24-bit capture as the bridge writes it.
static std::string capture_bmp(uint32_t w) {
    std::string bmp = "BM";
    std::string pixels(((w * 3 + 3) & ~3u) * 2, '\x7f');
    sup::put32(bmp, uint32_t(54 + pixels.size()));
    sup::put32(bmp, 0);
    sup::put32(bmp, 54);
    sup::put32(bmp, 40);
    sup::put32(bmp, w);
    sup::put32(bmp, 2);
    sup::put16(bmp, 1);
    sup::put16(bmp, 24);
    for (int i = 0; i < 6; i++) {
        sup::put32(bmp, 0);
    }
    return bmp + pixels;
}

TEST(menu_opening_captures_the_backdrop_within_its_deadline) {
    Fixture f(false, "rgds-experimental", {{"RGDS_CONTROL_FILE", "set"}});
    f.inputs->queued.push_back("game-menu");
    f.menu->poll();
    CHECK(!f.menu->menu);
    CHECK(f.menu->snapshot_deadline.has_value());
    CHECK(starts_with(text(f.menu->side(".capture")), "menu-"));
    CHECK(path_exists(f.menu->block));
    // A 4x2 (two panels side by side) 24-bit capture in the top file: the left half is the top panel. No lower
    // panel follows (a one-window engine): the menu waits 50 ms for it and no longer.
    write(f.menu->side(".capture-top.bmp"), capture_bmp(4));
    f.menu->poll();
    CHECK(!f.menu->menu);
    f.clock += .06;
    f.menu->poll();
    CHECK(f.menu->menu != nullptr);
    auto backdrop = text(f.menu->folder / "menu-background.bmp");
    CHECK(starts_with(backdrop, "BM"));
    CHECK_EQ(sup::le32(backdrop, 18), 2u);
}

// The Game menu's Screenshot tile saves the capture taken as the menu opened. That capture stopped at the upper panel
// and the game was paused before the lower one presented, so the tile saved one screen (2026-12-06).
TEST(menu_opening_waits_for_the_lower_panel_so_the_screenshot_tile_saves_both) {
    Fixture f(false, "rgds-experimental", {{"RGDS_CONTROL_FILE", "set"}});
    f.inputs->queued.push_back("game-menu");
    f.menu->poll();
    write(f.menu->side(".capture-top.bmp"), capture_bmp(2));
    f.clock += .02;
    f.menu->poll();
    CHECK(!f.menu->menu); // the game still runs: the lower panel is on its way
    CHECK(path_exists(f.menu->side(".capture")));
    write(f.menu->side(".capture-bottom.bmp"), capture_bmp(2));
    f.clock += .02;
    f.menu->poll();
    CHECK(f.menu->menu != nullptr);
    CHECK(!f.menu->snapshot_deadline);
    CHECK(!path_exists(f.menu->side(".capture")));
    write(f.menu->ready, std::to_string(f.menu->ui->pid));
    f.request("screenshot");
    CHECK_EQ(f.menu->jobs.size(), size_t(1));
    CHECK(path_exists(f.menu->folder / "screenshot-top.bmp"));
    CHECK(path_exists(f.menu->folder / "screenshot-bottom.bmp"));
}

TEST(menu_opening_does_not_wait_past_its_deadline_for_a_lower_panel) {
    Fixture f(false, "rgds-experimental", {{"RGDS_CONTROL_FILE", "set"}});
    f.inputs->queued.push_back("game-menu");
    f.menu->poll();
    f.clock += .17;
    write(f.menu->side(".capture-top.bmp"), capture_bmp(2));
    f.menu->poll();
    CHECK(!f.menu->menu); // the upper panel came late: its grace is cut by the deadline
    f.clock += .02;
    f.menu->poll();
    CHECK(f.menu->menu != nullptr);
}

TEST(bench_request_saves_the_settings_and_restarts_same_engine) {
    Fixture f(false, "rgds-experimental");
    write(f.menu->side(".bench"), "2 4 0\n");
    f.menu->poll();
    auto g = fields(f.menu->player / "library" / game_key(f.menu->rom) / "game.ini");
    CHECK_EQ(get(g, "rgds_scale"), std::string("2"));
    CHECK_EQ(get(g, "rgds_2d"), std::string("4"));
    CHECK_EQ(get(g, "rgds_adaptive"), std::string("0"));
    CHECK(f.menu->restart_same_core);
    CHECK_EQ(f.menu->pending->action, std::string("save-quit"));
}

TEST(no_checkpoint_games_say_so) {
    Fixture f;
    f.menu->rom = f.root / "roms/gw/Ball.mgw";
    f.request("save");
    CHECK(!f.menu->pending);
    CHECK(contains(f.status("message"), "keeps no checkpoints"));
}

// ---- lid, power key, idle ----------------------------------------------------------------------------------------

TEST(lid_debounce_startup_deferred_close_and_no_resleep_until_stable_open) {
    TempDir t;
    double clock = 100;
    sup::monotonic_source() = [&] {
        return clock;
    };
    auto hw = std::make_unique<FakeHardware>(t.path);
    auto* h = hw.get();
    sup::LidSleep lid(t.path, std::move(hw));

    struct Step {
        std::optional<bool> closed;
        bool ready, expected;
    };

    std::vector<Step> cycles = {
        {std::nullopt, true, false}, {true, true, false},         {true, true, true},   {true, true, false},
        {std::nullopt, true, false}, {true, true, false},         {true, true, false},  {false, true, false},
        {true, true, false},         {true, true, false},         {false, true, false}, {false, true, false},
        {true, false, false},        {true, false, false},        {true, true, true},   {true, true, false},
        {false, true, false},        {std::nullopt, true, false}, {true, true, false},  {true, true, false},
        {false, true, false},        {false, true, false},        {true, true, false},  {false, true, false},
        {false, true, false},        {true, true, false},         {true, true, true}};
    for (auto& s : cycles) {
        clock += .21;
        h->closed = s.closed;
        CHECK_EQ(lid.poll(s.ready), s.expected);
    }
    // Off stays off.
    write_fields(t.path / "system.ini", OrderedFields{{"schema", "1"}, {"lid", "0"}});
    sup::LidSleep off(t.path, std::make_unique<FakeHardware>(t.path));
    static_cast<FakeHardware*>(off.hardware.get())->closed = true;
    clock += .21;
    CHECK(!off.poll());
    clock += .21;
    CHECK(!off.poll());
    sup::monotonic_source() = [] {
        return rgds::run::monotonic();
    };
}

TEST(lid_close_sleeps_the_game_with_engine_and_menu_stopped) {
    Fixture f;
    f.hardware->closed = true;
    f.hardware->during_sleep = [&] {
        CHECK(f.menu->paused);
        CHECK(path_exists(f.menu->block));
        CHECK_EQ(f.menu->ui->signals.back(), SIGSTOP);
    };
    f.clock += .1;
    f.menu->poll();
    f.clock += .1;
    f.menu->poll();
    CHECK_EQ(f.hardware->lid_sleeps, 1);
    CHECK_EQ(f.menu->ui->signals.back(), SIGCONT);
    CHECK(f.menu->paused); // the menu was open: the game stays paused under it
    CHECK(path_exists(f.menu->block));
    CHECK(path_exists(f.menu->folder / "game-menu.wake")); // the stopped menu is told it was woken
    f.clock += .1;
    f.menu->poll();
    CHECK_EQ(f.hardware->lid_sleeps, 1);
}

TEST(lid_sleep_while_playing_resumes_and_a_failure_is_survived) {
    Fixture f(false);
    f.hardware->closed = true;
    f.hardware->fail = true;
    std::ostringstream captured;
    auto* old = std::cout.rdbuf(captured.rdbuf());
    f.clock += .1;
    f.menu->poll();
    f.clock += .1;
    f.menu->poll();
    std::cout.rdbuf(old);
    CHECK(contains(captured.str(), "Lid sleep failed: fixture suspend failure"));
    CHECK(!f.menu->paused);
    CHECK_EQ(f.child->signals.back(), SIGCONT);
    CHECK(!path_exists(f.menu->block));
    CHECK(path_exists(f.menu->side(".resume")));
}

TEST(power_key_press_sleeps_hold_powers_off_never_the_waking_press) {
    Fixture f(false, "dscore");
    int pipe_fds[2];
    CHECK(::pipe(pipe_fds) == 0);
    ::fcntl(pipe_fds[0], F_SETFL, O_NONBLOCK);
    f.menu->power_key = std::make_unique<sup::PowerKey>(pipe_fds[0]);
    auto event = [&](int kind, int code, int value) {
        auto b = sup::event_bytes(uint16_t(kind), uint16_t(code), value);
        CHECK(::write(pipe_fds[1], b.data(), b.size()) == ssize_t(b.size()));
    };
    event(1, 114, 1);
    event(1, 116, 1);
    f.menu->poll();
    CHECK_EQ(f.hardware->sleeps, 0);
    event(0, 3, 0);
    event(1, 116, 0);
    f.menu->poll();
    CHECK_EQ(f.hardware->sleeps, 0);
    event(1, 116, 1);
    event(1, 116, 0);
    event(1, 116, 1);
    f.hardware->during_sleep = [&] {
        CHECK(f.menu->paused);
    };
    f.menu->poll();
    CHECK_EQ(f.hardware->sleeps, 1);
    CHECK_EQ(f.hardware->lid_sleeps, 0);
    CHECK(!f.menu->paused);
    event(1, 116, 0);
    f.menu->poll();
    CHECK_EQ(f.hardware->sleeps, 1);
    // Held two seconds: power off (the request left for the launcher), the game saves.
    auto request = f.root / "poweroff-requested";
    auto saved = POWEROFF_REQUEST();
    POWEROFF_REQUEST() = request;
    f.clock += 5;
    event(1, 116, 1);
    f.menu->poll();
    f.clock += 2.5;
    f.menu->poll();
    CHECK(path_exists(request));
    CHECK(f.menu->pending.has_value());
    CHECK_EQ(f.menu->pending->action, std::string("save-quit"));
    CHECK(!f.menu->restart);
    POWEROFF_REQUEST() = saved;
    ::close(pipe_fds[1]);
}

TEST(idle_timers_and_counting) {
    TempDir t;
    CHECK((sup::idle_timers(t.path) == std::pair<int, int>{60, 0}));
    write_fields(t.path / "system.ini", OrderedFields{{"dim", "1"}, {"game_sleep", "2"}});
    CHECK((sup::idle_timers(t.path) == std::pair<int, int>{30, 1200}));
    write_fields(t.path / "system.ini", OrderedFields{{"dim", "x"}, {"game_sleep", "9"}});
    CHECK((sup::idle_timers(t.path) == std::pair<int, int>{60, 0}));
    double clock = 10;
    sup::monotonic_source() = [&] {
        return clock;
    };
    sup::IdleWatch watch("/nonexistent", false);
    int fds[2];
    CHECK(::pipe(fds) == 0);
    ::fcntl(fds[0], F_SETFL, O_NONBLOCK);
    watch.add(fds[0], {{0, {128.0, 64.0}}});
    CHECK(watch.counts(fds[0], 1, 304, 1));
    CHECK(watch.counts(fds[0], 3, 0x10, 1));
    CHECK(!watch.counts(fds[0], 3, 0x10, 0));
    CHECK(watch.counts(fds[0], 3, 0x35, 5));
    CHECK(!watch.counts(fds[0], 3, 0, 150));
    CHECK(watch.counts(fds[0], 3, 0, 250));
    clock = 15;
    CHECK_EQ(watch.idle(), 5.0);
    auto b = sup::event_bytes(1, 304, 1);
    CHECK(::write(fds[1], b.data(), b.size()) == 24);
    CHECK_EQ(watch.idle(), 0.0);
    clock = 20;
    watch.touch();
    CHECK_EQ(watch.idle(), 0.0);
    ::close(fds[1]);
    sup::monotonic_source() = [] {
        return rgds::run::monotonic();
    };
}

TEST(dim_lowers_every_panel_and_restores_exactly) {
    TempDir t;
    write(t.path / "class/backlight/a/brightness", "200\n");
    write(t.path / "class/backlight/b/brightness", "1\n");
    sup::PanelDim dim(t.path);
    dim.dim(25, 0);
    CHECK(dim.dimmed());
    CHECK_EQ(strip(text(t.path / "class/backlight/a/brightness")), std::string("50"));
    CHECK_EQ(strip(text(t.path / "class/backlight/b/brightness")), std::string("1"));
    dim.restore();
    CHECK(!dim.dimmed());
    CHECK_EQ(strip(text(t.path / "class/backlight/a/brightness")), std::string("200"));
    dim.dim(25, 2.0); // a slide, cut by restore
    dim.restore();
    CHECK_EQ(strip(text(t.path / "class/backlight/a/brightness")), std::string("200"));
}

TEST(idle_dims_then_sleeps_the_game) {
    Fixture f(false);
    write_fields(f.menu->data / "system.ini", OrderedFields{{"dim", "1"}, {"game_sleep", "1"}});
    write(f.root / "sys/class/backlight/a/brightness", "100");
    f.menu->panels = std::make_unique<sup::PanelDim>(f.root / "sys");
    f.menu->idle = std::make_unique<sup::IdleWatch>("/nonexistent", false);
    f.clock += 31;
    f.menu->poll();
    CHECK(f.menu->panels->dimmed());
    f.clock += 600;
    f.menu->poll();
    CHECK_EQ(f.hardware->sleeps, 1);
    CHECK(!f.menu->panels->dimmed());
}

// ---- MenuInput ---------------------------------------------------------------------------------------------------

struct Pad {
    int fds[2];
    MenuInput inputs{std::nullopt, std::nullopt, false};

    explicit Pad(bool anbernic = false, bool calibrated = false) {
        CHECK(::pipe(fds) == 0);
        ::fcntl(fds[0], F_SETFL, O_NONBLOCK);
        inputs.add_device(fds[0], anbernic, calibrated, false);
    }

    ~Pad() { ::close(fds[1]); }

    void key(int code, int value) {
        auto b = sup::event_bytes(1, uint16_t(code), value);
        CHECK(::write(fds[1], b.data(), b.size()) == 24);
    }
};

TEST(menu_input_start_plus_menu_is_home_and_lone_menu_waits) {
    double clock = 50;
    sup::monotonic_source() = [&] {
        return clock;
    };
    Pad pad;
    pad.key(315, 1);
    pad.key(316, 1);
    CHECK_EQ(pad.inputs.poll().value_or(""), std::string("home"));
    pad.key(315, 0);
    pad.key(316, 0);
    clock += 1;
    CHECK(!pad.inputs.poll());
    pad.key(316, 1);
    CHECK(!pad.inputs.poll());
    pad.key(316, 0);
    clock += .2;
    CHECK_EQ(pad.inputs.poll().value_or(""), std::string("menu"));
    pad.key(139, 1); // KEY_MENU: the dedicated game-menu key
    CHECK_EQ(pad.inputs.poll().value_or(""), std::string("game-menu"));
    sup::monotonic_source() = [] {
        return rgds::run::monotonic();
    };
}

TEST(menu_input_menu_plus_r_is_a_screenshot_and_holds_the_menu) {
    double clock = 50;
    sup::monotonic_source() = [&] {
        return clock;
    };
    Pad pad;
    pad.key(316, 1);
    pad.key(309, 1); // R on the stock numbering (304 + 5)
    CHECK_EQ(pad.inputs.poll().value_or(""), std::string("screenshot"));
    pad.key(309, 0);
    pad.key(316, 0);
    clock += 1;
    CHECK(!pad.inputs.poll());
    CHECK(pad.inputs.chord_holds_menu(clock - .7));
    sup::monotonic_source() = [] {
        return rgds::run::monotonic();
    };
}

TEST(menu_input_fast_forward_button_on_calibrated_pad) {
    double clock = 50;
    sup::monotonic_source() = [&] {
        return clock;
    };
    Pad pad(false, true);
    pad.inputs.speed.source = "r2";
    pad.inputs.speed.suppressed = false;
    pad.key(315 - 304 + 304 + 0, 0); // a release of start: nothing
    pad.key(304 + 11, 1);            // r2
    CHECK_EQ(pad.inputs.poll().value_or(""), std::string("fast-forward-on"));
    pad.key(304 + 11, 0);
    CHECK_EQ(pad.inputs.poll().value_or(""), std::string("fast-forward-off"));
    sup::monotonic_source() = [] {
        return rgds::run::monotonic();
    };
}

TEST(menu_input_checkpoint_buttons_save_on_press_and_load_on_hold) {
    double clock = 50;
    sup::monotonic_source() = [&] {
        return clock;
    };
    Pad pad(false, true);
    pad.inputs.states.save = "l2";
    pad.inputs.states.load = "r2";
    pad.key(304 + 10, 1); // l2
    CHECK_EQ(pad.inputs.poll().value_or(""), std::string("save-state"));
    pad.key(304 + 10, 0);
    CHECK(!pad.inputs.poll());
    pad.key(304 + 11, 1); // r2
    CHECK(!pad.inputs.poll());
    clock += .6;
    CHECK_EQ(pad.inputs.poll().value_or(""), std::string("load-state"));
    pad.key(304 + 11, 0);
    CHECK(!pad.inputs.poll());
    sup::monotonic_source() = [] {
        return rgds::run::monotonic();
    };
}

TEST(menu_input_profile_from_controls_files) {
    TempDir t;
    write_fields(
        t.path / "controls.ini",
        OrderedFields{{"shortcut", "anbernic"}, {"fast_forward_button", "l2"}, {"fast_forward_mode", "toggle"}});
    MenuInput inputs(t.path, t.path / "roms/dc/Game.gdi", false);
    CHECK_EQ(inputs.shortcut.mode, std::string("anbernic"));
    CHECK_EQ(inputs.speed.source, std::string("l2"));
    CHECK_EQ(inputs.speed.mode, std::string("toggle"));
    CHECK(inputs.speed_chord); // a Dreamcast trigger
    auto profile = sup::load_control_profile(t.path, std::nullopt);
    write_fields(t.path / "controls.ini", OrderedFields{{"preset", "ab-swap"}});
    profile = sup::load_control_profile(t.path, std::nullopt);
    CHECK_EQ(profile.get("bind_a"), std::string("b"));
    CHECK_EQ(profile.get("fast_forward_button"), std::string("r2"));
    CHECK_EQ(profile.get("save_state_button"), std::string("none"));
    CHECK_EQ(profile.get("load_state_button"), std::string("none"));
}

TEST(system_of_follows_play_options) {
    CHECK_EQ(sup::system_of("/data/roms/gba/Game.gba"), std::string("gba"));
    CHECK_EQ(sup::system_of("/data/roms/md/Sonic.bin"), std::string("md"));
    CHECK_EQ(sup::system_of("/data/roms/md/Disc.cue"), std::string("segacd"));
    CHECK_EQ(sup::system_of("/data/roms/psx/Disc.cue"), std::string("psx"));
    CHECK_EQ(sup::system_of("/data/roms/saturn/Disc.cue"), std::string("saturn"));
    CHECK_EQ(sup::system_of("/mnt/Roms/SS/Disc.chd"), std::string("saturn"));
    CHECK(sup::game_triggers("saturn") == std::vector<std::string>({"l2", "r2"}));
    CHECK_EQ(sup::system_of("/mnt/Roms/PICO/cart.png"), std::string("pico8"));
    CHECK_EQ(sup::system_of("/data/roms/scummvm/anything.xyz"), std::string("scummvm"));
    CHECK_EQ(sup::system_of("/data/roms/n64/x.7z"), std::string("n64"));
    CHECK_EQ(sup::system_of("/data/roms/whatever/x.nds"), std::string("nds"));
    CHECK_EQ(sup::system_of("/data/ports/game.sh"), std::string("ports"));
    CHECK_EQ(sup::engine_for("/data/ports/game.sh"), std::string("portmaster"));
    CHECK_EQ(sup::engine_for("/x/y.nds"), std::string("rgds-experimental"));
}

TEST(stop_outside_mixer_retries_until_the_process_is_out) {
    auto state = std::make_shared<FakeState>();
    FakeProc proc(state);
    int calls = 0;
    bool ok = sup::stop_outside_mixer(
        proc, [&]() -> std::optional<long> { return ++calls < 3 ? std::optional<long>(456) : std::optional<long>(0); },
        [](long) { return true; }, 50, 0);
    CHECK(ok);
    CHECK((state->signals == std::vector<int>{SIGSTOP, SIGCONT, SIGSTOP, SIGCONT, SIGSTOP}));
    state->signals.clear();
    CHECK(!sup::stop_outside_mixer(proc, []() -> std::optional<long> { return 456; }, [](long) { return true; }, 2, 0));
}

TEST(sha256_matches_known_digests) {
    sup::Sha256 h;
    CHECK_EQ(h.hexdigest(), std::string("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    sup::Sha256 abc;
    abc.update("abc", 3);
    CHECK_EQ(abc.hexdigest(), std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
}

TEST(volume_keys_step_the_saved_level_and_tell_the_bridge) {
    struct FakeMixer : sup::Mixer {
        int level = 65;

        int query() override { return level; }

        void set(int l) override { level = sup::dac_percent(l); }

        void speakers(int) override {}
    };

    TempDir t;
    write_fields(t.path / "volume.ini", OrderedFields{{"schema", "1"}, {"volume", "50"}});
    auto watch =
        std::make_unique<VolumeWatch>(t.path, std::make_unique<sup::Volume>(t.path, std::make_unique<FakeMixer>()));
    int fds[2];
    CHECK(::pipe(fds) == 0);
    ::fcntl(fds[0], F_SETFL, O_NONBLOCK);
    watch->start(std::vector<int>{fds[0]});
    auto b = sup::event_bytes(1, 115, 1) + sup::event_bytes(1, 115, 0);
    CHECK(::write(fds[1], b.data(), b.size()) == 48);
    for (int i = 0; i < 200 && get(fields(t.path / "volume.ini"), "volume") != "55"; i++) {
        sleep_seconds(.005);
    }
    CHECK_EQ(get(fields(t.path / "volume.ini"), "volume"), std::string("55"));
    for (int i = 0; i < 200 && get(fields(t.path / "session/volume-hud.ini"), "volume") != "55"; i++) {
        sleep_seconds(.005);
    }
    CHECK_EQ(get(fields(t.path / "session/volume-hud.ini"), "volume"), std::string("55"));
    watch->close();
    ::close(fds[1]);
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: rgds_run_supervisor_test <repo root> [filter]" << std::endl;
        return 2;
    }
    ROOT = argv[1];
    std::string filter = argc > 2 ? argv[2] : "";
    int ran = 0;
    for (auto& [name, test] : registry()) {
        if (!filter.empty() && name.find(filter) == std::string::npos) {
            continue;
        }
        current = name;
        int before = failures;
        try {
            test();
        } catch (const std::exception& error) {
            failures++;
            std::cerr << "FAIL " << name << ": exception " << error.what() << std::endl;
        }
        ran++;
        if (failures == before) {
            std::cout << "ok " << name << std::endl;
        }
    }
    std::cout << ran << " tests, " << checks << " checks, " << failures << " failures" << std::endl;
    return failures ? 1 : 0;
}
