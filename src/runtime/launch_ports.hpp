#pragma once
// A PortMaster port or an app on the runner (docs/ARCHITECTURE.md#game-runner): runtime/port_runner.py (the cgroup
// leaf, the private mount namespace and its binds, the evdev drain, the key grab, PortMenu) and runtime/drm_lease.py
// (the panels' DRM leases on RG DS OS). Also a game held behind Home taken back (emulators.attach_held, held_game.Held,
// log_fifo): a process that is not this runner's child, supervised by its /proc identity.
//
// Test seams (never set on a handheld): RGDS_RUN_TEST_CGROUPS=<folder> plays the cgroup2 root with a plain folder
// (nothing is mounted or unshared; freezing and killing go by signals); RGDS_RUN_TEST_IDENTITY=kill reads a process's
// identity as "is it alive" where there is no /proc (macOS); RGDS_RUN_TEST_TWO_SCREENS=1 (with the cgroup seam) runs a
// Pocket Native kit launcher as on RG DS OS, with no helper.
#include "launch_parts.hpp"

#include <array>
#include <mutex>
#include <poll.h>
#include <set>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#ifdef __linux__
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/syscall.h>
#endif

namespace rgds::run {

// ---- processes the runner did not start -------------------------------------------------------------------------

// A Proc the runner holds but does not own (the engine, seen by the menu).
struct ProcRef : sup::Proc {
    sup::Proc& target;

    explicit ProcRef(sup::Proc& p) : target(p) {}

    long pid() const override { return target.pid(); }

    std::optional<int> poll() override { return target.poll(); }

    std::optional<int> wait(double timeout = -1) override { return target.wait(timeout); }

    void send_signal(int sig) override { target.send_signal(sig); }

    void terminate() override { target.terminate(); }

    void kill() override { target.kill(); }
};

// The engine a PortMenu will watch, before it exists (PortMenu(None, ...) then attach(child)).
struct LateProc : sup::Proc {
    sup::Proc* target = nullptr;

    long pid() const override { return target ? target->pid() : -1; }

    std::optional<int> poll() override { return target ? target->poll() : std::nullopt; }

    std::optional<int> wait(double timeout = -1) override { return target ? target->wait(timeout) : std::nullopt; }

    void send_signal(int sig) override {
        if (target) {
            target->send_signal(sig);
        }
    }

    void terminate() override {
        if (target) {
            target->terminate();
        }
    }

    void kill() override {
        if (target) {
            target->kill();
        }
    }
};

// held_game.Held: Popen's surface over a held game. Not our child, so its exit code is unknown and reads as 0.
struct HeldProc : sup::Proc {
    long number;
    std::string start;
    std::optional<int> returncode;

    HeldProc(long pid_, std::string start_) : number(pid_), start(std::move(start_)) {}

    long pid() const override { return number; }

    std::optional<int> poll() override {
        if (!returncode && held_game::identity(number) != std::optional<std::string>(start)) {
            returncode = 0;
        }
        return returncode;
    }

    std::optional<int> wait(double timeout = -1) override {
        double deadline = monotonic() + timeout;
        while (!poll()) {
            if (timeout >= 0 && monotonic() >= deadline) {
                return std::nullopt;
            }
            sleep_seconds(.02);
        }
        return returncode;
    }

    void send_signal(int sig) override {
        if (!poll() && ::kill(pid_t(number), sig) != 0 && errno == ESRCH) {
            returncode = 0;
        }
    }

    // A stopped process takes SIGTERM only once it runs again.
    void terminate() override {
        send_signal(SIGTERM);
        send_signal(SIGCONT);
    }

    void kill() override { send_signal(SIGKILL); }
};

// terminate, wait, kill and wait: what the runner does to an engine that must end.
inline void stop_proc(sup::Proc& p, double timeout) {
    if (p.poll()) {
        return;
    }
    p.terminate();
    if (!p.wait(timeout)) {
        p.kill();
        p.wait();
    }
}

namespace held_game {

inline const char* LOG_FIFO = "rgds-held-log.fifo";

// held_game.fifo_dir: a memory file system's folder that takes a FIFO (never the data partition: exFAT has none).
inline fs::path fifo_dir() {
    auto chosen = getenv_opt("RGDS_HELD_FIFO_DIR").value_or("");
    if (!chosen.empty()) {
        return chosen;
    }
    for (auto folder : {"/run/rgds", "/dev/shm", "/tmp"}) {
        if (is_dir(folder) && ::access(folder, W_OK) == 0) {
            return folder;
        }
    }
    auto tmp = getenv_opt("TMPDIR").value_or("/tmp");
    return tmp;
}

// held_game.log_fifo: a FIFO for the held game's log, opened read-write so it never reads as ended. Throws OsError.
inline std::pair<fs::path, int> log_fifo() {
    auto path = fifo_dir() / LOG_FIFO;
    make_dirs(path.parent_path());
    unlink_missing_ok(path);
    if (::mkfifo(path.c_str(), 0600) != 0) {
        throw_errno(path.string());
    }
    int fd = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        throw_errno(path.string());
    }
    return {path, fd};
}

} // namespace held_game

// emulators.attach_held: the held game back on the panels, continued and told to take them again, its log into a FIFO
// read here. nullptr when it doesn't answer (it is ended; the game starts afresh).
inline std::unique_ptr<HeldProc> attach_held(const Json& held, const fs::path& data, EngineLog& engine_log) {
    auto pid_value = held.find("pid");
    long pid = long(pid_value->is_int() ? pid_value->integer() : parse_int(pid_value->str()).value_or(0));
    auto process = std::make_unique<HeldProc>(pid, held.string_or("start"));
    held_game::forget(data);
    std::optional<fs::path> fifo;
    int stream = -1;
    try {
        auto [path, fd] = held_game::log_fifo();
        fifo = path;
        stream = fd;
    } catch (const OsError& error) {
        // No FIFO: the game still comes back, its log left off (never a failed launch over a log).
        std::cerr << "No log for the game held behind Home (" << error.what() << ")" << std::endl;
    }
    auto control = data / "session/emulator.control";
    auto token = std::to_string(::getpid()) + "-unpark-" + std::to_string(monotonic_ns());
    write_then_replace(sup::with_suffix(control, ".pending"), control,
                       fifo ? token + " unpark:" + fifo->string() + "\n" : token + " unpark\n");
    process->send_signal(SIGCONT);
    double deadline = monotonic() + 5;
    while (monotonic() < deadline && !process->poll()) {
        auto result = read_fields(fs::path(control.string() + ".result"));
        if (get(result, "token") == token) {
            if (get(result, "state") == "unparked") {
                if (stream >= 0) {
                    engine_log.start(stream);
                }
                std::cout << "Back to the game held behind Home" << std::endl;
                return process;
            }
            break;
        }
        sleep_seconds(.02);
    }
    std::cerr << "The game held behind Home did not come back; starting it again" << std::endl;
    if (stream >= 0) {
        ::close(stream);
    }
    process->terminate();
    if (!process->wait(3)) {
        process->kill();
    }
    return nullptr;
}

// ---- port_runner.py --------------------------------------------------------------------------------------------

namespace port_runner {

inline std::optional<fs::path> test_cgroups() {
    auto chosen = getenv_opt("RGDS_RUN_TEST_CGROUPS").value_or("");
    return chosen.empty() ? std::nullopt : std::optional<fs::path>(chosen);
}

inline fs::path CGROUPS() {
    return test_cgroups().value_or("/run/rgds-cgroup");
}

// Android stays, frozen, for a while after its game (runtime/android.py). Any other game gets that memory back first.
inline void stop_android(const fs::path& app) {
    if (!rgds_os() || !is_dir("/run/android/cg/android")) {
        return;
    }
    try {
        Child::spawn({"python3", "-B", (app / "runtime/android.py").string(), "stop"}).wait(15);
    } catch (const std::exception& error) {
        std::cerr << "RGDS android: " << error.what() << std::endl;
    }
}

inline fs::path LEAF() {
    return CGROUPS() / "rgds-port";
}

// cgroup2 at /run/rgds-cgroup (the stock card mounts no cgroup filesystem).
inline void mount_cgroups() {
    if (is_file(CGROUPS() / "cgroup.procs")) {
        return;
    }
    make_dirs(CGROUPS());
    if (test_cgroups()) {
        std::ofstream(CGROUPS() / "cgroup.procs");
        return;
    }
    auto child = Child::spawn({"mount", "-t", "cgroup2", "none", CGROUPS().string()});
    auto code = child.wait(10);
    if (!code) {
        child.kill();
        child.wait();
        throw LaunchError("Command '['mount', '-t', 'cgroup2', 'none', '" + CGROUPS().string() +
                          "']' timed out after 10 seconds");
    }
    if (*code != 0) {
        throw LaunchError("Command '['mount', '-t', 'cgroup2', 'none', '" + CGROUPS().string() +
                          "']' returned non-zero exit status " + std::to_string(*code) + ".");
    }
}

inline std::vector<long> members() {
    auto text = read_file(LEAF() / "cgroup.procs");
    if (!text) {
        return {};
    }
    std::vector<long> pids;
    std::istringstream words(*text);
    std::string word;
    while (words >> word) {
        auto value = parse_int(word);
        if (!value) {
            return {};
        }
        pids.push_back(long(*value));
    }
    if (test_cgroups()) {
        // A plain folder: the kernel would list only the living.
        std::vector<long> alive;
        for (long pid : pids) {
            if (::kill(pid_t(pid), 0) == 0) {
                alive.push_back(pid);
            }
        }
        return alive;
    }
    return pids;
}

inline bool write_control(const fs::path& path, const std::string& value) {
    int fd = ::open(path.c_str(), O_WRONLY | O_CLOEXEC | (test_cgroups() ? O_CREAT | O_TRUNC : 0), 0644);
    if (fd < 0) {
        return false;
    }
    bool ok = ::write(fd, value.data(), value.size()) == ssize_t(value.size());
    ::close(fd);
    return ok;
}

// End every process in the leaf: SIGKILL through cgroup.kill, then wait until it is empty.
inline bool kill_leaf(double timeout = 3.0) {
    if (!is_dir(LEAF())) {
        return true;
    }
    if (test_cgroups() || !write_control(LEAF() / "cgroup.freeze", "0") ||
        !write_control(LEAF() / "cgroup.kill", "1")) {
        for (long pid : members()) {
            ::kill(pid_t(pid), SIGKILL);
        }
    }
    double deadline = monotonic() + timeout;
    while (!members().empty() && monotonic() < deadline) {
        sleep_seconds(.05);
    }
    return members().empty();
}

inline void remove_leaf() {
    if (test_cgroups()) {
        std::error_code ec;
        fs::remove_all(LEAF(), ec);
        if (ec) {
            throw OsError(ec.value(), ec.message());
        }
        return;
    }
    if (::rmdir(LEAF().c_str()) != 0) {
        throw_errno(LEAF().string());
    }
}

// (source, target) bind mounts made inside each port's namespace (prepare_binds); nothing outside it changes.
inline std::vector<std::pair<std::string, std::string>>& BINDS() {
    static std::vector<std::pair<std::string, std::string>> binds;
    return binds;
}

// Our PortMaster wherever a script might look for one: $HOME/.local/share/PortMaster and /roms/ports/PortMaster.
inline std::vector<std::pair<std::string, std::string>> prepare_binds(const fs::path& root = {}) {
    ports::Folders folders(root);
    BINDS().clear();
    for (auto& target : {folders.home / ".local/share/PortMaster", fs::path("/roms/ports/PortMaster")}) {
        try {
            // A mount point is made only inside our own folder on the games card, never on the system's disk.
            auto parents = py_parents(target);
            bool ours =
                std::any_of(parents.begin(), parents.end(), [&](const fs::path& p) { return S(p) == S(folders.root); });
            if (!path_exists(target) && ours) {
                make_dirs(target);
            }
            if (is_dir(target)) {
                BINDS().emplace_back(S(folders.control), S(resolve(target)));
            }
        } catch (const OsError&) {}
    }
    return BINDS();
}

// librgds-drm-lease.so for LD_PRELOAD: $LIB picks each loader's own build.
inline std::string lease_shims(const fs::path& app) {
    return S(app / "runtime/portmaster_files/kms/$LIB/librgds-drm-lease.so");
}

// An app whose app.ini asks for both screens, or a Pocket Native kit's game launcher (its engine draws the 3DS's two
// screens on the two panels), on RG DS OS (the only place both can be leased to it).
inline bool is_android(const fs::path& rom) {
    return sup::is_android_suffix(sup::py_suffix(rom.string()));
}

inline bool two_screen_app(const fs::path& rom) {
    if (is_android(rom)) {
        return rgds_os();
    }
    if (!ports::apps::is_app(rom)) {
        return rgds_os() && !ports::pocket_kit_title(rom).empty();
    }
    return rgds_os() && get(ports::apps::manifest(py_parent(rom)), "screens") == "both";
}

// preexec_fn of the port's bash: its own session, mount namespace and cgroup leaf. In the forked child: on a failure
// it says so and exits 127 (Python raised SubprocessError in the runner instead).
inline void enter_port() {
    auto fail = [](const char* what) {
        char line[160];
        int n = std::snprintf(line, sizeof line, "RGDS port: %s: %s\n", what, std::strerror(errno));
        (void)!::write(2, line, size_t(std::max(0, n)));
        ::_exit(127);
    };
    ::setsid();
    if (!test_cgroups()) {
#ifdef __linux__
        if (::unshare(CLONE_NEWNS) != 0) {
            fail("unshare");
        }
        if (::mount(nullptr, "/", nullptr, MS_REC | MS_PRIVATE, nullptr) != 0) {
            fail("private mounts");
        }
        for (auto& [source, target] : BINDS()) {
            ::mount(source.c_str(), target.c_str(), nullptr, MS_BIND, nullptr);
        }
#else
        errno = ENOSYS;
        fail("unshare");
#endif
    }
    auto pid = std::to_string(::getpid());
    int fd = ::open((LEAF() / "cgroup.procs").c_str(), O_WRONLY | (test_cgroups() ? O_APPEND | O_CREAT : 0), 0644);
    if (fd < 0) {
        fail("cgroup.procs");
    }
    if (test_cgroups()) {
        pid += "\n";
    }
    if (::write(fd, pid.data(), pid.size()) != ssize_t(pid.size())) {
        fail("cgroup.procs");
    }
    ::close(fd);
}

// Read away what queued in the port's evdev descriptors while it was frozen (pidfd_getfd).
inline int drain_inputs(const std::vector<long>& pids) {
    int drained = 0;
#ifdef __linux__
    for (long pid : pids) {
        auto folder = fs::path("/proc") / std::to_string(pid) / "fd";
        std::error_code ec;
        fs::directory_iterator it(folder, ec), end;
        if (ec) {
            continue;
        }
        int pidfd = -1;
        for (; it != end; it.increment(ec)) {
            if (ec) {
                break;
            }
            char target[256];
            auto n = ::readlink(it->path().c_str(), target, sizeof target - 1);
            if (n < 0) {
                continue;
            }
            target[n] = 0;
            if (!starts_with(target, "/dev/input/event")) {
                continue;
            }
            if (pidfd < 0) {
                pidfd = int(::syscall(434, pid, 0)); // pidfd_open
                if (pidfd < 0) {
                    break;
                }
            }
            auto number = parse_int(it->path().filename().string());
            if (!number) {
                continue;
            }
            int copy = int(::syscall(438, pidfd, int(*number), 0)); // pidfd_getfd
            if (copy < 0) {
                continue;
            }
            // The copy shares the port's open file, so this empties the port's queue.
            char buffer[24 * 64];
            for (int i = 0; i < 64; i++) {
                struct pollfd p = {copy, POLLIN, 0};
                if (poll_retry(&p, 1, 0) <= 0) {
                    break;
                }
                if (::read(copy, buffer, sizeof buffer) <= 0) {
                    break;
                }
                drained++;
            }
            ::close(copy);
        }
        if (pidfd >= 0) {
            ::close(pidfd);
        }
    }
#else
    (void)pids;
#endif
    return drained;
}

// While the menu is open: the key devices Weston reads (the RG DS's arrow/A/Home keys) go to nobody.
class KeyGrab {
public:
    std::vector<int> held;

    void grab() {
#ifdef __linux__
        if (!held.empty()) {
            return;
        }
        std::vector<std::string> nodes;
        std::error_code ec;
        for (fs::directory_iterator it("/dev/input", ec), end; !ec && it != end; it.increment(ec)) {
            if (starts_with(it->path().filename().string(), "event")) {
                nodes.push_back(it->path().string());
            }
        }
        std::sort(nodes.begin(), nodes.end());
        auto bit = [](const unsigned char* bits, int code) {
            return bool(bits[code / 8] & (1 << (code % 8)));
        };
        for (auto& node : nodes) {
            int fd = ::open(node.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) {
                continue;
            }
            unsigned char bits[96] = {};
            if (::ioctl(fd, 0x80604521, bits) >= 0 && bit(bits, 103) && bit(bits, 108) && !bit(bits, 304) &&
                !bit(bits, 330) && ::ioctl(fd, 0x40044590, 1) >= 0) { // EVIOCGBIT(EV_KEY, 96), EVIOCGRAB
                held.push_back(fd);
                continue;
            }
            ::close(fd);
        }
#endif
    }

    void release() {
#ifdef __linux__
        for (int fd : held) {
            ::ioctl(fd, 0x40044590, 0);
            ::close(fd);
        }
#endif
        held.clear();
    }

    ~KeyGrab() { release(); }
};

} // namespace port_runner

// ---- drm_lease.py ----------------------------------------------------------------------------------------------

namespace drm_lease {

inline unsigned long iowr(unsigned number, unsigned size) {
    return (3ul << 30) | (size << 16) | ('d' << 8) | number;
}

inline const unsigned long SET_CLIENT_CAP = (1ul << 30) | (16 << 16) | ('d' << 8) | 0x0d;
inline const unsigned long SET_MASTER = ('d' << 8) | 0x1e;
inline const unsigned long GETRESOURCES = iowr(0xA0, 64), GETENCODER = iowr(0xA6, 20), GETCONNECTOR = iowr(0xA7, 80),
                           GETPROPERTY = iowr(0xAA, 64), GETPLANERESOURCES = iowr(0xB5, 16), GETPLANE = iowr(0xB6, 32),
                           OBJ_GETPROPERTIES = iowr(0xB9, 32), CREATE_LEASE = iowr(0xC6, 24),
                           REVOKE_LEASE = iowr(0xC9, 4);
inline const uint32_t DSI = 16, OBJECT_PLANE = 0xeeeeeeee, PLANE_PRIMARY = 1;

struct CardRes {
    uint64_t fbs, crtcs, connectors, encoders;
    uint32_t count_fbs, count_crtcs, count_connectors, count_encoders, min_w, max_w, min_h, max_h;
};

struct ConnectorRec {
    uint64_t encoders, modes, props, values;
    uint32_t count_modes, count_props, count_encoders, encoder_id, connector_id, type, type_id, connection, mm_w, mm_h,
        subpixel, pad;
};

struct EncoderRec {
    uint32_t encoder_id, type, crtc_id, possible_crtcs, possible_clones;
};

struct PlaneRes {
    uint64_t planes;
    uint32_t count, pad;
};

struct PlaneRec {
    uint32_t plane_id, crtc_id, fb_id, possible_crtcs, gamma_size, count_formats;
    uint64_t formats;
};

struct ObjProps {
    uint64_t props, values;
    uint32_t count, obj_id, obj_type, pad;
};

struct PropRec {
    uint64_t values, enums;
    uint32_t prop_id, flags;
    char name[32];
    uint32_t count_values, count_enums;
};

struct LeaseRec {
    uint64_t objects;
    uint32_t count, flags, lessee, fd;
};

static_assert(sizeof(CardRes) == 64 && sizeof(ConnectorRec) == 80 && sizeof(EncoderRec) == 20 &&
                  sizeof(PlaneRes) == 16 && sizeof(PlaneRec) == 32 && sizeof(ObjProps) == 32 && sizeof(PropRec) == 64 &&
                  sizeof(LeaseRec) == 24,
              "DRM ioctl records");

[[noreturn]] inline void fail(const std::string& what) {
    throw OsError(errno ? errno : ENODEV, what);
}

// The display card, opened as master. Throws OsError when it is not ours to lease (another master holds it).
class Card {
public:
    int fd = -1;
    std::string path;

    explicit Card(const std::string& chosen = "") {
#ifdef __linux__
        std::vector<std::string> candidates = chosen.empty()
                                                  ? std::vector<std::string>{"/dev/dri/card0", "/dev/dri/card1"}
                                                  : std::vector<std::string>{chosen};
        for (auto& candidate : candidates) {
            int f = ::open(candidate.c_str(), O_RDWR | O_CLOEXEC);
            if (f < 0) {
                continue;
            }
            try {
                if (!resources(f)[2].empty()) { // panfrost's card node has no connectors
                    fd = f;
                    path = candidate;
                    break;
                }
            } catch (const OsError&) {}
            ::close(f);
        }
        if (fd < 0) {
            errno = 0;
            throw OsError(0, "no display card");
        }

        struct {
            uint64_t capability, value;
        } cap = {2, 1}; // DRM_CLIENT_CAP_UNIVERSAL_PLANES

        if (::ioctl(fd, SET_MASTER, 0) != 0 || ::ioctl(fd, SET_CLIENT_CAP, &cap) != 0) {
            int code = errno;
            close();
            throw OsError(code, std::strerror(code));
        }
#else
        (void)chosen;
        throw OsError(ENODEV, "no display card");
#endif
    }

    Card(const Card&) = delete;
    Card& operator=(const Card&) = delete;

    ~Card() { close(); }

    void ioctl(unsigned long request, void* record) const { ioctl(fd, request, record); }

    static void ioctl(int f, unsigned long request, void* record) {
#ifdef __linux__
        if (::ioctl(f, request, record) != 0) {
            fail("DRM ioctl");
        }
#else
        (void)f, (void)request, (void)record;
        errno = ENOSYS;
        fail("DRM ioctl");
#endif
    }

    // (fbs, crtcs, connectors, encoders)
    static std::array<std::vector<uint32_t>, 4> resources(int f) {
#ifdef __linux__
        CardRes head{};
        ioctl(f, GETRESOURCES, &head);
        std::array<std::vector<uint32_t>, 4> ids;
        uint32_t counts[4] = {head.count_fbs, head.count_crtcs, head.count_connectors, head.count_encoders};
        for (int i = 0; i < 4; i++) {
            ids[size_t(i)].resize(std::max<uint32_t>(counts[i], 1));
        }
        CardRes body{};
        body.fbs = uintptr_t(ids[0].data());
        body.crtcs = uintptr_t(ids[1].data());
        body.connectors = uintptr_t(ids[2].data());
        body.encoders = uintptr_t(ids[3].data());
        body.count_fbs = counts[0];
        body.count_crtcs = counts[1];
        body.count_connectors = counts[2];
        body.count_encoders = counts[3];
        ioctl(f, GETRESOURCES, &body);
        uint32_t got[4] = {body.count_fbs, body.count_crtcs, body.count_connectors, body.count_encoders};
        for (int i = 0; i < 4; i++) {
            ids[size_t(i)].resize(std::min(got[i], counts[i]));
        }
        return ids;
#else
        (void)f;
        errno = ENOSYS;
        fail("DRM");
#endif
    }

    struct Connector {
        uint32_t id;
        std::vector<uint32_t> possible;
        uint32_t active;
    };

    // {name: (connector id, possible CRTC ids, current CRTC id or 0)} for the DSI connectors.
    std::map<std::string, Connector> connectors() const {
        auto res = resources(fd);
        auto& crtcs = res[1];
        std::map<std::string, Connector> found;
        for (auto connector : res[2]) {
            ConnectorRec query{};
            query.connector_id = connector;
            ioctl(GETCONNECTOR, &query);
            uint32_t count = query.count_encoders;
            std::vector<uint32_t> encoders(std::max<uint32_t>(count, 1));
            ConnectorRec body{};
            body.encoders = uintptr_t(encoders.data());
            body.count_encoders = count;
            body.connector_id = connector;
            ioctl(GETCONNECTOR, &body);
            if (body.type != DSI) {
                continue;
            }
            Connector c{connector, {}, 0};
            for (uint32_t i = 0; i < std::min(body.count_encoders, count); i++) {
                EncoderRec record{};
                record.encoder_id = encoders[i];
                ioctl(GETENCODER, &record);
                for (size_t k = 0; k < crtcs.size(); k++) {
                    if ((record.possible_crtcs & (1u << k)) &&
                        std::find(c.possible.begin(), c.possible.end(), crtcs[k]) == c.possible.end()) {
                        c.possible.push_back(crtcs[k]);
                    }
                }
                if (encoders[i] == body.encoder_id && record.crtc_id) {
                    c.active = record.crtc_id;
                }
            }
            found["DSI-" + std::to_string(body.type_id)] = c;
        }
        return found;
    }

    std::optional<uint64_t> plane_type(uint32_t plane) const {
        ObjProps head{};
        head.obj_id = plane;
        head.obj_type = OBJECT_PLANE;
        ioctl(OBJ_GETPROPERTIES, &head);
        uint32_t count = head.count;
        std::vector<uint32_t> props(std::max<uint32_t>(count, 1));
        std::vector<uint64_t> values(std::max<uint32_t>(count, 1));
        ObjProps body{};
        body.props = uintptr_t(props.data());
        body.values = uintptr_t(values.data());
        body.count = count;
        body.obj_id = plane;
        body.obj_type = OBJECT_PLANE;
        ioctl(OBJ_GETPROPERTIES, &body);
        for (uint32_t i = 0; i < count; i++) {
            PropRec record{};
            record.prop_id = props[i];
            ioctl(GETPROPERTY, &record);
            if (std::string(record.name, strnlen(record.name, sizeof record.name)) == "type") {
                return values[i];
            }
        }
        return std::nullopt;
    }

    // {CRTC id: its primary plane}: VOP2 gives each video port one primary plane that only it may use.
    std::map<uint32_t, uint32_t> primary_planes() const {
        auto crtcs = resources(fd)[1];
        PlaneRes head{};
        ioctl(GETPLANERESOURCES, &head);
        uint32_t count = head.count;
        std::vector<uint32_t> planes(std::max<uint32_t>(count, 1));
        PlaneRes body{};
        body.planes = uintptr_t(planes.data());
        body.count = count;
        ioctl(GETPLANERESOURCES, &body);
        std::map<uint32_t, uint32_t> found;
        for (uint32_t i = 0; i < count; i++) {
            PlaneRec record{};
            record.plane_id = planes[i];
            ioctl(GETPLANE, &record);
            if (plane_type(planes[i]) != std::optional<uint64_t>(PLANE_PRIMARY)) {
                continue;
            }
            std::vector<uint32_t> owners;
            for (size_t k = 0; k < crtcs.size(); k++) {
                if (record.possible_crtcs & (1u << k)) {
                    owners.push_back(crtcs[k]);
                }
            }
            if (owners.size() == 1) {
                found.emplace(owners[0], planes[i]);
            }
        }
        return found;
    }

    // (lessee descriptor, lessee id) holding objects; the descriptor is inheritable (it is handed to a child).
    std::pair<int, uint32_t> lease(const std::vector<uint32_t>& objects) const {
        LeaseRec record{};
        record.objects = uintptr_t(objects.data());
        record.count = uint32_t(objects.size());
        ioctl(CREATE_LEASE, &record);
        return {int(record.fd), record.lessee};
    }

    // The lessee loses its objects at once; false when it was gone already.
    bool revoke(uint32_t lessee) const {
        try {
            uint32_t id = lessee;
            ioctl(REVOKE_LEASE, &id);
            return true;
        } catch (const OsError&) {
            return false;
        }
    }

    void close() {
        if (fd >= 0) {
            ::close(fd);
        }
        fd = -1;
    }
};

// The top and bottom panels leased apart. The helper inherits fds["bottom"]; the port's processes ask the socket for a
// lease of the top panel each (serve). close() ends them all. together: one lease of both panels from the socket.
class PanelLeases {
    struct Shared {
        std::mutex lock;
        std::map<std::string, uint32_t> current;
    };

public:
    std::unique_ptr<Card> card;
    std::map<std::string, int> fds;
    std::map<std::string, std::vector<uint32_t>> objects;
    std::shared_ptr<Shared> shared = std::make_shared<Shared>();
    int server = -1;
    std::string socket_path;

    PanelLeases(const std::string& top = "DSI-2", const std::string& bottom = "DSI-1", const std::string& path = "",
                bool together = false)
        : card(std::make_unique<Card>()) {
        socket_path = path.empty() ? "/run/rgds/drm-lease-" + std::to_string(::getpid()) + ".sock" : path;
        try {
            auto connectors = card->connectors();
            auto planes = card->primary_planes();
            std::set<uint32_t> taken;
            for (auto [role, name] :
                 std::vector<std::pair<std::string, std::string>>{{"top", top}, {"bottom", bottom}}) {
                auto it = connectors.find(name);
                if (it == connectors.end()) {
                    throw OsError(0, "no " + name + " connector");
                }
                std::vector<uint32_t> choices;
                if (it->second.active) {
                    choices.push_back(it->second.active);
                }
                choices.insert(choices.end(), it->second.possible.begin(), it->second.possible.end());
                std::optional<uint32_t> crtc;
                for (auto c : choices) {
                    if (!taken.count(c) && planes.count(c)) {
                        crtc = c;
                        break;
                    }
                }
                if (!crtc) {
                    throw OsError(0, "no CRTC with a primary plane for " + name);
                }
                taken.insert(*crtc);
                objects[role] = {it->second.id, *crtc, planes[*crtc]};
            }
            if (together) {
                auto both = objects["top"];
                both.insert(both.end(), objects["bottom"].begin(), objects["bottom"].end());
                objects["both"] = both;
                serve("both");
            } else {
                fds["bottom"] = lease("bottom");
                serve("top");
            }
        } catch (...) {
            close();
            throw;
        }
    }

    PanelLeases(const PanelLeases&) = delete;
    PanelLeases& operator=(const PanelLeases&) = delete;

    ~PanelLeases() { close(); }

    // A new lease of role's panel; the previous holder's is revoked first (one lessee per object).
    int lease(const std::string& role) {
        std::lock_guard<std::mutex> guard(shared->lock);
        auto it = shared->current.find(role);
        if (it != shared->current.end()) {
            card->revoke(it->second);
            shared->current.erase(it);
        }
        auto [fd, lessee] = card->lease(objects[role]);
        shared->current[role] = lessee;
        return fd;
    }

    // Hand out leases of role's panel on socket_path: one per connection, as SCM_RIGHTS.
    void serve(const std::string& role) {
        ::unlink(socket_path.c_str());
        server = ::socket(AF_UNIX, SOCK_SEQPACKET, 0);
        if (server < 0) {
            throw_errno("socket");
        }
        ::fcntl(server, F_SETFD, FD_CLOEXEC);
        struct sockaddr_un address{};
        address.sun_family = AF_UNIX;
        std::strncpy(address.sun_path, socket_path.c_str(), sizeof address.sun_path - 1);
        if (::bind(server, reinterpret_cast<sockaddr*>(&address), sizeof address) != 0) {
            throw_errno(socket_path);
        }
        ::chmod(socket_path.c_str(), 0600);
        if (::listen(server, 4) != 0) {
            throw_errno(socket_path);
        }
        int listening = server;
        std::thread([this, listening, role] {
            block_runner_signals();
            while (true) {
                int client = ::accept(listening, nullptr, nullptr);
                if (client < 0) {
                    if (errno == EINTR) {
                        continue;
                    }
                    return; // closed
                }
                char buffer[16];
                int fd = -1;
                try {
                    (void)!::recv(client, buffer, sizeof buffer, 0);
                    fd = lease(role);
                } catch (const std::exception& error) {
                    std::cout << "RGDS port: no lease for a port process: " << error.what() << std::endl;
                    ::close(client);
                    continue;
                }
                char byte = 'L';
                struct iovec io = {&byte, 1};
                char control[CMSG_SPACE(sizeof(int))] = {};
                struct msghdr message{};
                message.msg_iov = &io;
                message.msg_iovlen = 1;
                message.msg_control = control;
                message.msg_controllen = sizeof control;
                auto header = CMSG_FIRSTHDR(&message);
                header->cmsg_level = SOL_SOCKET;
                header->cmsg_type = SCM_RIGHTS;
                header->cmsg_len = CMSG_LEN(sizeof(int));
                std::memcpy(CMSG_DATA(header), &fd, sizeof fd);
                (void)!::sendmsg(client, &message, 0);
                ::close(fd); // the process holds it now; its lease ends when it exits
                ::close(client);
            }
        }).detach();
    }

    void environment(Env& env, const std::string& role) const {
        env["RGDS_DRM_CARD"] = card->path;
        if (role == "bottom") {
            env["RGDS_DRM_LEASE_FD"] = std::to_string(fds.at("bottom"));
        } else {
            env["RGDS_DRM_LEASE_SOCKET"] = socket_path;
        }
        if (role == "both") {
            // SDL's kmsdrm lists a lessee's connectors in id order: which of its two displays is the top panel.
            bool top_first = objects.at("top")[0] < objects.at("bottom")[0];
            env["RGDS_APP_TOP_DISPLAY"] = top_first ? "0" : "1";
            env["RGDS_APP_BOTTOM_DISPLAY"] = top_first ? "1" : "0";
        }
    }

    void close() {
        if (server >= 0) {
            ::shutdown(server, SHUT_RDWR);
            ::close(server);
            server = -1;
            ::unlink(socket_path.c_str());
        }
        for (auto& [_, fd] : fds) {
            ::close(fd);
        }
        fds.clear();
        if (card) {
            std::lock_guard<std::mutex> guard(shared->lock);
            for (auto& [_, lessee] : shared->current) {
                card->revoke(lessee);
            }
            shared->current.clear();
            card->close();
        }
    }
};

} // namespace drm_lease

// ---- port_runner.PortMenu --------------------------------------------------------------------------------------

class PortMenu : public GameMenu {
public:
    LateProc* late;
    std::unique_ptr<sup::OwnedChild> companion;
    std::unique_ptr<drm_lease::PanelLeases> leases; // RG DS OS: the panels' DRM leases (start_companion)
    fs::path state_file, port_status;
    long long state_token = 0;
    port_runner::KeyGrab keys;
    bool user_stopped = false, manager = false, two_screens = false, attached = false;
    // A Pocket Native kit's game: its engine has its own menu on Menu and Back, so only the home shortcut closes it.
    bool own_menu = false;

    PortMenu(const fs::path& app_, const fs::path& data_, const std::string& core_, const fs::path& rom_,
             const Env& environment_, std::unique_ptr<MenuInput> inputs_)
        : PortMenu(new LateProc(), app_, data_, core_, rom_, environment_, std::move(inputs_)) {}

private:
    PortMenu(LateProc* raw, const fs::path& app_, const fs::path& data_, const std::string& core_, const fs::path& rom_,
             const Env& environment_, std::unique_ptr<MenuInput> inputs_)
        : GameMenu(std::unique_ptr<sup::Proc>(raw), app_, data_, core_, rom_, environment_, std::move(inputs_), false),
          late(raw) {
        state_file = folder / "port-menu.state";
        port_status = folder / "port-status.ini";
        // PortMaster itself (its entry), not a port.
        manager = sup::py_name(rom.string()) == "PortMaster.sh" && sup::folder_name(rom.parent_path()) == "entry";
        // A two-screen app has both panels and no helper: Home closes it (stop_port), and the app saves as it goes.
        own_menu = !ports::apps::is_app(rom) && !ports::pocket_kit_title(rom).empty();
        two_screens = port_runner::two_screen_app(rom) || (own_menu && port_runner::test_cgroups() &&
                                                           env_get(environment, "RGDS_RUN_TEST_TWO_SCREENS") == "1");
        for (auto& path : {state_file, port_status}) {
            unlink_missing_ok(path);
        }
        port_runner::mount_cgroups();
        if (is_dir(port_runner::LEAF())) {
            port_runner::kill_leaf();
            port_runner::remove_leaf();
        }
        if (::mkdir(port_runner::LEAF().c_str(), 0755) != 0) {
            throw_errno(port_runner::LEAF().string());
        }
    }

public:
    // ---- the helper ----
    Env companion_environment() {
        Env env = sup::clean_environment();
        for (auto key : {"XDG_RUNTIME_DIR", "WAYLAND_DISPLAY", "RGDS_SDL_LIBRARY", "SDL_VIDEODRIVER",
                         "SDL_RENDER_DRIVER", "SDL_RENDER_BATCHING", "TZ", "RGDS_MENU_EXTERNAL", "RGDS_INPUT_PROFILE",
                         "RGDS_SESSION_PLATFORM", "RGDS_TOP_DISPLAY", "RGDS_BOTTOM_DISPLAY", "RGDS_LID_DEV",
                         "RGDS_LID_WAKEUP", "RGDS_TOUCH_DEV", "RGDS_INPUT_AMBIGUOUS", "LD_LIBRARY_PATH"}) {
            if (env_has(environment, key)) {
                env[key] = environment.at(key);
            }
        }
        env["RGDS_SYSTEM_MANAGED"] = "1";
        env["RGDS_VOLUME_EXTERNAL"] = "1";
        env["RGDS_MENU_READY_FILE"] = ready.string();
        env["RGDS_TOUCH_GRAB"] = "1";
        env["SDL_VIDEODRIVER"] = "wayland";
        if (leases) {
            // The bottom panel is the only display the helper sees; it reads the port's picture for the touch pad
            // from the top panel's connector, which on RG DS OS is DSI-2.
            env["SDL_VIDEODRIVER"] = "kmsdrm";
            env["RGDS_PORT_LEASE"] = "1";
            env["RGDS_SCANOUT_CONNECTOR"] = "DSI-2";
            env.erase("SDL_KMSDRM_FIRST");
            env["LD_PRELOAD"] = port_runner::lease_shims(app);
            leases->environment(env, "bottom");
        }
        return env;
    }

    // The port's half of the leases (RG DS OS): returns the descriptors the port inherits: none.
    std::vector<int> port_leases(Env& env) {
        if (!leases) {
            return {};
        }
        leases->environment(env, two_screens ? "both" : "top");
        Strings parts;
        for (auto& p : Strings{port_runner::lease_shims(app), env_get(env, "LD_PRELOAD")}) {
            if (!p.empty()) {
                parts.push_back(p);
            }
        }
        env["LD_PRELOAD"] = join(parts, " ");
        return {};
    }

    void write_state(const std::string& state) {
        state_token++;
        write_fields(state_file, OrderedFields{{"state", state}, {"token", std::to_string(state_token)}}, false);
    }

    // The helper maps its windows now, before the port, so the port is the last window and keeps focus.
    bool start_companion(double timeout = 6.0) {
        unlink_missing_ok(ready);
        write_state("idle");
        if (port_runner::is_android(rom)) {
            return false; // src/android/view.c opens the card itself: it needs planes no lease holds
        }
        if (two_screens) {
            if (!rgds_os()) {
                return false; // elsewhere the app gets the top screen only (apps.launch_plan)
            }
            try {
                leases = std::make_unique<drm_lease::PanelLeases>("DSI-2", "DSI-1", "", true);
            } catch (const OsError& error) {
                std::cerr << "RGDS app: no panel lease (" << error.what() << "); it opens the card itself" << std::endl;
            }
            return false;
        }
        if (rgds_os()) {
            try {
                leases = std::make_unique<drm_lease::PanelLeases>("DSI-2", "DSI-1");
            } catch (const OsError& error) {
                // The port then opens the card itself and has both panels; Home returns home, with no menu.
                std::cerr << "RGDS port: no panel leases (" << error.what() << "); the port runs without the menu"
                          << std::endl;
                return false;
            }
        }
        std::vector<std::string> command = {(app / "bin/rgds-launcher").string(),
                                            "--port-menu",
                                            "--app",
                                            app.string(),
                                            "--data",
                                            data.string(),
                                            "--game-core",
                                            core,
                                            "--game-rom",
                                            rom.string()};
        auto env = companion_environment();
        if (env_get(env, "RGDS_SESSION_PLATFORM") == "independent" && !env_get(env, "RGDS_TOP_DISPLAY").empty() &&
            !env_get(env, "RGDS_BOTTOM_DISPLAY").empty()) {
            for (auto& part :
                 Strings{"--top-display", env["RGDS_TOP_DISPLAY"], "--bottom-display", env["RGDS_BOTTOM_DISPLAY"]}) {
                command.push_back(part);
            }
        }
        SpawnOptions options;
        options.env = &env;
        if (leases) {
            options.pass_fds = {leases->fds.at("bottom")};
        }
        companion = std::make_unique<sup::OwnedChild>(Child::spawn(command, options));
        double deadline = monotonic() + timeout;
        while (monotonic() < deadline && !companion->poll()) {
            auto text = read_text(ready);
            if (text && strip(*text) == std::to_string(companion->pid())) {
                return true;
            }
            sleep_seconds(.05);
        }
        auto code = companion->poll();
        char seconds[16];
        std::snprintf(seconds, sizeof seconds, "%.0f", timeout);
        std::cerr << "RGDS port: the menu helper did not show within " << seconds
                  << " s; exit=" << (code ? std::to_string(*code) : std::string("None")) << std::endl;
        return false;
    }

    void attach(sup::Proc& engine) {
        late->target = &engine;
        attached = true;
        began = sup::now();
    }

    // ---- freeze and thaw ----
    void freeze(bool frozen) {
        if (port_runner::is_android(rom) && !port_runner::test_cgroups()) { // a cgroup of its own (container.py)
            port_runner::write_control("/run/android/cg/android/cgroup.freeze", frozen ? "1" : "0");
        }
        auto leaf = port_runner::LEAF();
        if (port_runner::test_cgroups() || !port_runner::write_control(leaf / "cgroup.freeze", frozen ? "1" : "0")) {
            if (!port_runner::test_cgroups()) {
                std::cerr << "RGDS port: cgroup freeze: " << std::strerror(errno) << std::endl;
            }
            for (long pid : port_runner::members()) {
                ::kill(pid_t(pid), frozen ? SIGSTOP : SIGCONT);
            }
            return;
        }
        double deadline = monotonic() + .2;
        while (monotonic() < deadline) {
            auto events = read_file(leaf / "cgroup.events");
            if (!events) {
                return;
            }
            if ((events->find("frozen 1") != std::string::npos) == frozen) {
                return;
            }
            sleep_seconds(.002);
        }
    }

    void pause() override {
        if (paused || !attached || child.poll()) {
            return;
        }
        auto members = port_runner::members();
        std::set<long> tree(members.begin(), members.end());
        bool clear = false;
        for (int i = 0; i < 50; i++) {
            freeze(true);
            // Never leave the port frozen inside the shared mixer's critical section (stop_outside_mixer).
            auto holder = sup::mixer_holder();
            if (!holder || !tree.count(*holder)) {
                clear = true;
                break;
            }
            freeze(false);
            sleep_seconds(.002);
        }
        if (!clear) {
            std::cerr << "RGDS port: the port still held the shared mixer while frozen." << std::endl;
        }
        paused = true;
    }

    void resume_engine() override {
        if (paused && attached && !child.poll()) {
            port_runner::drain_inputs(port_runner::members());
            freeze(false);
        }
        paused = false;
    }

    // ---- opening and closing ----
    void open() override { open_ready(); }

    void open_ready() override { open_ready_port(false); }

    void open_ready_port(bool switcher) {
        if (menu || !attached || child.poll()) {
            return;
        }
        // The helper reads which view to show from the status once it turns into the menu.
        view_request = switcher ? 1 : 0;
        switcher_requested = switcher;
        try {
            prepare_switcher();
        } catch (const OsError& error) {
            switch_games.clear();
            std::cerr << "Game switcher unavailable: " << error.what() << std::endl;
        }
        pause();
        keys.grab();
        sup::touch(block);
        last_toggle = sup::now();
        publish("paused");
        write_state("menu");
        menu = std::make_unique<ProcRef>(*companion);
        direct_ready = true;
        menu_began = sup::now();
    }

    void close_menu() override {
        if (!menu && !paused) {
            return;
        }
        write_state("idle");
        if (menu_began) {
            menu_seconds += sup::now() - *menu_began;
            menu_began.reset();
        }
        menu.reset();
        for (auto& path : {trigger, home_trigger, game_menu_trigger}) {
            unlink_missing_ok(path);
        }
        try {
            keys.release();
            resume_engine();
        } catch (...) {
            unlink_missing_ok(block);
            throw;
        }
        unlink_missing_ok(block);
    }

    // Return home, restart or switch games: SIGTERM to every process, a moment to save, then cgroup.kill.
    void stop_port() {
        user_stopped = true;
        publish("busy", manager ? "Closing PortMaster…" : "Closing the port…");
        for (long pid : port_runner::members()) {
            ::kill(pid_t(pid), SIGTERM);
        }
        keys.release();
        resume_engine();
        double deadline = monotonic() + 3;
        while (!child.poll() && monotonic() < deadline) {
            sleep_seconds(.05);
        }
        port_runner::kill_leaf();
    }

    void force_quit() override { stop_port(); }

    // A port has no checkpoint to save first: it saves itself as it closes, and the launcher powers off.
    void power_off_after_sleep() override {
        if (!path_exists(POWEROFF_REQUEST()) || child.poll()) {
            return;
        }
        restart = false;
        switch_target.reset();
        stop_port();
    }

    // A port the player closed (menu, Select+Start) came home normally.
    int port_result(int result) const { return user_stopped ? 0 : result; }

    void switch_game(const std::string& index) override {
        auto target = switch_choice(index);
        if (!target) {
            return;
        }
        restart = false;
        switch_target = target;
        stop_port();
    }

    std::optional<SwitchGame> completed_switch() override {
        return attached && child.poll() ? switch_target : std::nullopt;
    }

    // ---- the supervisor loop ----
    void poll() override {
        if (!attached) {
            return;
        }
        if (lid->poll(!child.poll())) {
            sleep_for_lid();
            return;
        }
        auto press = power_key->poll(!child.poll());
        if (press == std::optional<std::string>("sleep")) {
            sleep_for_lid(false);
            return;
        }
        if (press == std::optional<std::string>("poweroff")) {
            power_off_held();
            return;
        }
        auto key = inputs->poll();
        // PortMaster games have neither fast-forward nor checkpoints.
        if (key && (starts_with(*key, "fast-forward-") || *key == "save-state" || *key == "load-state")) {
            key.reset();
        }
        // The Anbernic button (or the info screen's .menu) opens the switcher, the home shortcut (or .home) goes home,
        // Home opens the game menu and Home again resumes. PortMaster has only its two-choice sheet.
        bool home = path_exists(home_trigger), switcher = path_exists(trigger),
             game_menu = path_exists(game_menu_trigger);
        for (auto& path : {trigger, home_trigger, game_menu_trigger}) {
            unlink_missing_ok(path);
        }
        std::string wanted = home || key == std::optional<std::string>("home")       ? "home"
                             : switcher || key == std::optional<std::string>("menu") ? "switcher"
                             : game_menu || key                                      ? "menu"
                                                                                     : "";
        if (manager && !wanted.empty()) {
            wanted = "menu";
        }
        if (!wanted.empty() && !child.poll() && sup::now() - last_toggle >= .3) {
            last_toggle = sup::now();
            if (!companion) {
                // No helper to show a menu in (a two-screen app, or RG DS OS without panel leases): home. A kit game
                // keeps every key but the home shortcut for its own menu, whose Quit comes home.
                if (!own_menu || wanted == "home") {
                    stop_port();
                }
            } else if (wanted == "home") {
                if (!menu) {
                    open_ready_port(false);
                }
                stop_port();
            } else if (wanted == "switcher") {
                if (!menu) {
                    open_ready_port(true);
                } else {
                    switcher_requested = true;
                    view_request++;
                    publish("paused");
                }
            } else if (!menu) {
                open();
            } else {
                close_menu();
            }
        }
        if (child.poll()) {
            close_menu();
            publish("home");
            return;
        }
        if (!menu) {
            return;
        }
        if (companion && companion->poll()) {
            std::cerr << "RGDS port: the menu helper exited; resuming the port." << std::endl;
            close_menu();
            return;
        }
        auto request_fields = read_fields(request);
        auto token = get(request_fields, "token"), action = get(request_fields, "action");
        if (token.empty() || token == last_request) {
            return;
        }
        last_request = accepted_request = token;
        std::cout << "RGDS port menu: " << token << " " << action << std::endl;
        if (action == "resume") {
            close_menu(); // the helper went back to its companion view itself
        } else if (action == "quit" || action == "save-quit" || action == "force-quit") {
            stop_port();
        } else if (action == "restart" || action == "reset-state") {
            restart = true;
            stop_port();
        } else if (starts_with(action, "switch:")) {
            switch_game(action.substr(7));
        } else {
            publish("error", "This is not available for ports.");
        }
    }

    void close() override {
        try {
            close_menu();
        } catch (...) {
            finish_port_close();
            throw;
        }
        finish_port_close();
    }

private:
    void finish_port_close() {
        port_runner::kill_leaf();
        try {
            port_runner::remove_leaf();
        } catch (const std::exception&) {}
        keys.release();
        power_key->close();
        if (companion && !companion->poll()) {
            companion->terminate();
            if (!companion->wait(2)) {
                companion->kill();
                companion->wait(-1);
            }
        }
        if (leases) {
            leases->close();
            leases.reset();
        }
        release_clocks();
        inputs->close();
        // Ports PortMaster just installed get their own pictures before the launcher lists them (portmaster.artwork
        // and notes stay in Python: image decoding).
        static const char* code =
            "import sys\nfrom pathlib import Path\nsys.path.insert(0, sys.argv[1])\n"
            "try:\n    from portmaster import artwork, notes\n    artwork(Path(sys.argv[2]), Path(sys.argv[3]))\n"
            "    notes(Path(sys.argv[3]))\nexcept Exception as error:\n"
            "    print('RGDS port: artwork: ' + str(error), file=sys.stderr, flush=True)\n";
        try {
            Child::spawn({"python3", "-B", "-c", code, (app / "runtime").string(), app.string(), data.string()}).wait();
        } catch (const std::exception& error) {
            std::cerr << "RGDS port: artwork: " << error.what() << std::endl;
        }
        for (auto& path : {state_file, port_status, ready}) {
            unlink_missing_ok(path);
        }
        if (overlay_path) {
            unlink_missing_ok(*overlay_path);
        }
    }
};

} // namespace rgds::run
