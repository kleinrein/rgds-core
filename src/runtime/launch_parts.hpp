#pragma once
// What emulators._run_once calls around the engine: engine_log.EngineLog, held_game, save_guard.protect,
// quick_resume.invalidate/record_exit, direct_display.DirectDisplay. Ports of those modules, same files, same words.
#include "launch_util.hpp"
#include "ps2_engine.hpp"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <dirent.h>
#include <mutex>
#include <poll.h>
#include <thread>

namespace rgds::run {

// ---- engine_log.py -----------------------------------------------------------------------------------------------

// Drains the engine's output into a bounded tail kept in RAM, saved as logs/<core>.log when the game ends.
class EngineLog {
public:
    fs::path path;
    std::string core;
    std::vector<std::string> command;
    std::string cwd;
    std::atomic<int> gpu_faults{0};    // "[KFAULT]" lines: PanVK GPU jobs the kernel terminated
    std::atomic<int> state_refused{0}; // DSCore could not read the state it was asked to load

    EngineLog(const fs::path& data, const std::string& core, std::vector<std::string> command, const std::string& cwd,
              size_t limit = 128 * 1024)
        : path(data / "logs" / (core + ".log")), core(core), command(std::move(command)), cwd(cwd), limit(limit) {}

    ~EngineLog() {
        if (worker.joinable()) {
            worker.detach();
        }
    }

    EngineLog(const EngineLog&) = delete;
    EngineLog& operator=(const EngineLog&) = delete;

    void append(const std::string& chunk) {
        std::lock_guard<std::mutex> hold(lock);
        gpu_faults += count(chunk, "[KFAULT]");
        state_refused += count(chunk, "state: cannot load");
        chunks.push_back(chunk);
        size += chunk.size();
        while (size > limit) {
            size_t excess = size - limit;
            auto first = std::move(chunks.front());
            chunks.pop_front();
            size_t removed = std::min(first.size(), excess);
            if (removed < first.size()) {
                chunks.push_front(first.substr(removed));
            }
            size -= removed;
            dropped += removed;
        }
    }

    // Takes ownership of fd (the engine's stdout); -1 keeps nothing.
    void start(int fd) {
        stream = fd;
        if (fd < 0) {
            return;
        }
        int wake[2];
        if (::pipe(wake) != 0) {
            throw_errno("pipe");
        }
        ::fcntl(wake[0], F_SETFD, FD_CLOEXEC);
        ::fcntl(wake[1], F_SETFD, FD_CLOEXEC);
        wake_reader = wake[0];
        wake_writer = wake[1];
        auto state = shared;
        worker = std::thread([this, state] {
            block_runner_signals();
            drain(state);
        });
    }

    // Writes the log; returns where it went. code: nullopt while the engine still runs.
    fs::path finish(std::optional<int> returncode = std::nullopt, const std::string& error = "") {
        // Descendants may inherit stdout after the engine has exited: an open inherited writer must not keep us here.
        deadline = monotonic() + .3;
        if (wake_writer >= 0) {
            char x = 'x';
            (void)!::write(wake_writer, &x, 1);
        }
        bool alive = false;
        if (worker.joinable()) {
            std::unique_lock<std::mutex> hold(shared->m);
            shared->cv.wait_for(hold, std::chrono::seconds(1), [&] { return shared->done; });
            alive = !shared->done;
            hold.unlock();
            if (alive) {
                worker.detach();
            } else {
                worker.join();
            }
        }
        if (wake_writer >= 0) {
            ::close(wake_writer);
            wake_writer = -1;
        }
        if (stream >= 0 && !alive) {
            ::close(stream);
            stream = -1;
        }
        std::string tail;
        size_t lost;
        {
            std::lock_guard<std::mutex> hold(lock);
            for (auto& c : chunks) {
                tail += c;
            }
            lost = dropped;
        }
        tail = utf8_replace(tail);
        std::string header = "Engine: " + core + "\nWorking directory: " + cwd + "\nCommand: " + py_repr(command) +
                             "\nExit code: " + (returncode ? std::to_string(*returncode) : "None") + "\n";
        if (!error.empty()) {
            header += "Runtime error: " + error + "\n";
        }
        if (lost) {
            header += "Earlier output discarded: " + std::to_string(lost) + " bytes\n";
        }
        auto pending = path.parent_path() / (path.stem().string() + ".log.partial");
        try {
            make_dirs(path.parent_path());
            write_then_replace(pending, path, header + "\n" + tail);
            // A crash keeps its own copy, which the next launch does not write over (a signal is a negative code).
            if (returncode && *returncode != 0) {
                std::ofstream crash(path.parent_path() / (core + "-crash.log"), std::ios::binary | std::ios::trunc);
                if (!crash) {
                    throw_errno((path.parent_path() / (core + "-crash.log")).string());
                }
                crash << header << "\n" << tail;
                if (!crash) {
                    throw_errno((path.parent_path() / (core + "-crash.log")).string());
                }
            }
        } catch (const OsError& failure) {
            // Keep the bounded crash tail even if the card went read-only mid-game; never a save destination.
            std::string templ = (fs::temp_directory_path() / ("rgds-" + core + "-XXXXXX.log")).string();
            std::vector<char> name(templ.begin(), templ.end());
            name.push_back('\0');
            int fd = ::mkstemps(name.data(), 4);
            if (fd >= 0) {
                auto text = header + "Log storage error: " + failure.what() + "\n\n" + tail;
                (void)!::write(fd, text.data(), text.size());
                ::close(fd);
                path = name.data();
            }
            std::cerr << "Engine diagnostics recovered to " << path.string() << std::endl;
        }
        ::unlink(pending.c_str());
        return path;
    }

private:
    struct Shared {
        std::mutex m;
        std::condition_variable cv;
        bool done = false;
    };

    size_t limit;
    std::deque<std::string> chunks;
    size_t size = 0, dropped = 0;
    std::mutex lock;
    int stream = -1, wake_reader = -1, wake_writer = -1;
    std::atomic<double> deadline{-1};
    std::thread worker;
    std::shared_ptr<Shared> shared = std::make_shared<Shared>();

    static int count(const std::string& hay, const std::string& needle) {
        int n = 0;
        for (size_t at = hay.find(needle); at != std::string::npos; at = hay.find(needle, at + needle.size())) {
            n++;
        }
        return n;
    }

    void drain(std::shared_ptr<Shared> state) {
        try {
            std::vector<char> buffer(64 * 1024);
            while (true) {
                double limit_at = deadline.load();
                if (limit_at >= 0 && monotonic() >= limit_at) {
                    break;
                }
                int timeout = limit_at < 0 ? -1 : std::max(0, int((limit_at - monotonic()) * 1000));
                struct pollfd fds[2] = {{stream, POLLIN, 0}, {wake_reader, POLLIN, 0}};
                int r = ::poll(fds, 2, timeout);
                if (r < 0) {
                    if (errno == EINTR) {
                        continue;
                    }
                    throw_errno("poll");
                }
                bool readable = fds[0].revents & (POLLIN | POLLHUP | POLLERR);
                if (fds[1].revents & POLLIN) {
                    char c;
                    (void)!::read(wake_reader, &c, 1);
                    if (!readable) {
                        break;
                    }
                }
                if (r == 0) {
                    if (deadline.load() >= 0) {
                        break;
                    }
                    continue;
                }
                if (!readable) {
                    continue;
                }
                auto n = ::read(stream, buffer.data(), buffer.size());
                if (n < 0 && errno == EINTR) {
                    continue;
                }
                if (n < 0) {
                    throw_errno("read");
                }
                if (n == 0) {
                    break;
                }
                append(std::string(buffer.data(), size_t(n)));
            }
        } catch (const std::exception& error) {
            append(std::string("\nOutput capture: ") + error.what() + "\n");
        }
        ::close(wake_reader);
        std::lock_guard<std::mutex> hold(state->m);
        state->done = true;
        state->cv.notify_all();
    }
};

// ---- held_game.py ------------------------------------------------------------------------------------------------

namespace held_game {
inline const char* RECORD = "session/held.json";

// records.process_identity, or the test seam's stand-in where there is no /proc (RGDS_RUN_TEST_IDENTITY=kill: alive).
inline std::optional<std::string> identity(long pid) {
    if (getenv_opt("RGDS_RUN_TEST_IDENTITY").value_or("") == "kill") {
        return pid > 1 && ::kill(pid_t(pid), 0) == 0 ? std::optional<std::string>("alive") : std::nullopt;
    }
    return process_identity(pid);
}

// held_game.holdable: RG DS Play parks a Flash game behind Home; RGDS_NO_PARK=1 never does.
inline bool holdable(const std::string& core, const fs::path& rom) {
    if (core != "rgds-play" || getenv_opt("RGDS_NO_PARK").value_or("") == "1") {
        return false;
    }
    return system_of(rom) == "flash";
}

inline void forget_files(const Json& held) {
    auto env = held.find("env");
    if (!env || !env->is_object()) {
        return;
    }
    for (auto key : {"RGDS_OVERLAY_FILE", "RGDS_FRAME_STATS"}) {
        auto v = env->string_or(key);
        if (starts_with(v, "/dev/shm/")) {
            ::unlink(v.c_str());
        }
    }
}

inline void forget(const fs::path& data) {
    unlink_missing_ok(data / RECORD);
}

// held_game.find: the held game's record while its process still runs (a stale record is removed).
inline std::optional<Json> find(const fs::path& data) {
    auto path = data / RECORD;
    auto text = read_file(path);
    if (!text && !path_exists(path)) {
        return std::nullopt;
    }
    std::optional<Json> held;
    bool alive = false;
    if (text) {
        try {
            held = json_parse(*text);
            auto pid = held->find("pid"), start = held->find("start");
            if (!pid || !start) {
                throw std::invalid_argument("record");
            }
            long long number = pid->is_int()      ? pid->integer()
                               : pid->is_string() ? parse_int(pid->str()).value_or(-1)
                                                  : throw std::invalid_argument("pid");
            bool truthy = start->is_string() ? !start->str().empty() : !start->is_null();
            alive = truthy && start->is_string() && identity(long(number)) == start->str();
        } catch (const std::exception&) {
            alive = false;
        }
    }
    if (alive) {
        return held;
    }
    ::unlink(path.c_str());
    if (held && held->is_object()) {
        forget_files(*held);
    }
    return std::nullopt;
}

inline bool identity_alive(long pid, const std::string& start) {
    return identity(pid) == start;
}

// held_game.end: ask the held game to stop (SIGTERM, then let it run), kill it if it doesn't.
inline bool end(const fs::path& data, double timeout = 5) {
    auto held = find(data);
    if (!held) {
        return false;
    }
    long pid = long(held->find("pid")->is_int() ? held->find("pid")->integer()
                                                : parse_int(held->find("pid")->str()).value_or(0));
    auto start = held->string_or("start");
    auto signal_it = [&](int sig) {
        if (identity_alive(pid, start)) {
            ::kill(pid_t(pid), sig);
        }
    };
    auto wait = [&](double seconds) {
        double deadline = monotonic() + seconds;
        while (identity_alive(pid, start)) {
            if (monotonic() >= deadline) {
                return false;
            }
            sleep_seconds(.02);
        }
        return true;
    };
    signal_it(SIGTERM);
    signal_it(SIGCONT);
    if (!wait(timeout)) {
        signal_it(SIGKILL);
        wait(2);
    }
    ::unlink((data / RECORD).c_str());
    forget_files(*held);
    std::cout << "Ended the game held behind Home: " << held->string_or("rom", "?") << std::endl;
    return true;
}

// held_game.record: the parked process, so the next launch of the same game finds it.
inline void record(const fs::path& data, pid_t pid, const std::string& core, const fs::path& rom, const Env& env,
                   const std::string& started) {
    auto path = data / RECORD;
    make_dirs(path.parent_path());
    Json j;
    j["pid"] = (long long)pid;
    auto start = identity(pid);
    j["start"] = start ? Json(*start) : Json();
    j["core"] = core;
    j["rom"] = path_text(rom);
    j["started"] = started;
    Json e = Json::Object{};
    for (auto& [k, v] : env) {
        if (starts_with(k, "RGDS_") || starts_with(k, "SDL_")) {
            e[k] = v;
        }
    }
    j["env"] = e;
    write_then_replace(path.parent_path() / "held.pending", path, json_dumps(j));
}
} // namespace held_game

// ---- save_guard.py -----------------------------------------------------------------------------------------------

namespace save_guard {
inline const char* HISTORY = "save-history";
constexpr size_t KEEP_SAVES = 10, KEEP_STATES = 2, KEEP_UPDATES = 4, KEEP_CONTENTS = 4;
constexpr long long MIN_FREE = 256LL * 1024 * 1024;
inline const char* DS = "rgds-experimental";
inline const std::string TANUKI = "emulators/rgds-play/3ds/.local/share/Tanuki3DS/3ds";

// Python sorts Paths by their parts.
inline bool path_less(const fs::path& a, const fs::path& b) {
    return split(path_text(a), '/') < split(path_text(b), '/');
}

inline std::string relative_posix(const fs::path& path, const fs::path& base) {
    auto p = path_text(path), b = path_text(base);
    if (!starts_with(p, b + "/")) {
        throw LaunchError("'" + p + "' is not in the subpath of '" + b + "'");
    }
    return p.substr(b.size() + 1);
}

// files_under: a file, or every regular file (not a link) below a folder.
inline std::vector<fs::path> files_under(const fs::path& path) {
    if (is_file(path)) {
        return {path};
    }
    if (!is_dir(path)) {
        return {};
    }
    std::vector<fs::path> found;
    std::vector<fs::path> pending = {path};
    while (!pending.empty()) {
        auto folder = pending.back();
        pending.pop_back();
        DIR* d = ::opendir(folder.c_str());
        if (!d) {
            continue;
        }
        while (auto entry = ::readdir(d)) {
            std::string name = entry->d_name;
            if (name == "." || name == "..") {
                continue;
            }
            auto p = folder / name;
            struct stat l{};
            if (::lstat(p.c_str(), &l) != 0) {
                continue;
            }
            if (S_ISDIR(l.st_mode)) {
                pending.push_back(p);
            } else if (S_ISREG(l.st_mode)) {
                found.push_back(p);
            }
        }
        ::closedir(d);
    }
    std::sort(found.begin(), found.end(), path_less);
    return found;
}

inline std::string signature(const fs::path& data, const std::vector<fs::path>& files, bool contents) {
    LaunchSha256 h;
    for (auto& path : files) {
        h.update(relative_posix(path, data));
        h.update("\0", 1);
        if (contents) {
            auto bytes = read_file(path);
            if (!bytes) {
                throw_errno(path.string());
            }
            h.update(*bytes);
        } else {
            h.update(std::to_string(size_of(path)) + " " + std::to_string(mtime_ns(path)));
        }
    }
    return h.hexdigest();
}

inline std::vector<fs::path> copies(const fs::path& folder) {
    std::vector<std::pair<unsigned long long, fs::path>> found;
    if (!is_dir(folder)) {
        return {};
    }
    for (auto& e : fs::directory_iterator(folder)) {
        auto name = e.path().filename().string();
        if (is_dir(e.path()) && is_digits(name)) {
            found.emplace_back(std::stoull(name), e.path());
        }
    }
    std::stable_sort(found.begin(), found.end(), [](auto& a, auto& b) { return a.first < b.first; });
    std::vector<fs::path> out;
    for (auto& f : found) {
        out.push_back(f.second);
    }
    return out;
}

inline void remove_tree(const fs::path& p) {
    std::error_code ec;
    fs::remove_all(p, ec);
    if (ec) {
        throw OsError(ec.value(),
                      "[Errno " + std::to_string(ec.value()) + "] " + ec.message() + ": '" + p.string() + "'");
    }
}

inline long long time_ns() {
    struct timespec ts{};
    ::clock_gettime(CLOCK_REALTIME, &ts);
    return (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

// keep_copy: a new generation unless the newest already holds the same; the new folder, or nullopt.
inline std::optional<fs::path> keep_copy(const fs::path& data, const fs::path& folder, std::vector<fs::path> files,
                                         size_t keep, bool contents = true) {
    std::vector<fs::path> kept;
    for (auto& p : files) {
        auto size = size_of(p);
        if (size < 0) {
            throw_errno(p.string());
        }
        if (size) {
            kept.push_back(p);
        }
    }
    if (kept.empty()) {
        return std::nullopt;
    }
    auto mark = signature(data, kept, contents);
    auto existing = copies(folder);
    if (!existing.empty() && is_file(existing.back() / ".signature")) {
        auto text = read_text(existing.back() / ".signature");
        if (!text) {
            throw_errno((existing.back() / ".signature").string());
        }
        if (*text == mark) {
            return std::nullopt;
        }
    }
    struct statvfs st{};
    if (::statvfs(data.c_str(), &st) != 0) {
        throw_errno(data.string());
    }
    long long total = 0;
    for (auto& p : kept) {
        total += size_of(p);
    }
    if ((long long)st.f_bavail * (long long)st.f_frsize - total < MIN_FREE) {
        std::cerr << "Save history: not enough space for another copy." << std::endl;
        return std::nullopt;
    }
    auto target = folder / std::to_string(time_ns());
    auto pending = folder / (target.filename().string() + ".pending");
    for (auto& path : kept) {
        auto copy = pending / relative_posix(path, data);
        make_dirs(copy.parent_path());
        copy_bytes(path, copy);
        struct stat s{};
        if (::stat(path.c_str(), &s) == 0) {
            struct timespec times[2];
#ifdef __APPLE__
            times[0] = s.st_atimespec;
            times[1] = s.st_mtimespec;
#else
            times[0] = s.st_atim;
            times[1] = s.st_mtim;
#endif
            ::utimensat(AT_FDCWD, copy.c_str(), times, 0);
        }
    }
    {
        std::ofstream out(pending / ".signature", std::ios::binary | std::ios::trunc);
        if (!out) {
            throw_errno((pending / ".signature").string());
        }
        out << mark;
        if (!out) {
            throw_errno((pending / ".signature").string());
        }
    }
    if (::rename(pending.c_str(), target.c_str()) != 0) {
        throw_errno(pending.string());
    }
    auto all = copies(folder);
    if (all.size() > keep) {
        for (size_t i = 0; i < all.size() - keep; i++) {
            remove_tree(all[i]);
        }
    }
    return target;
}

inline std::pair<std::string, std::vector<fs::path>> game_saves(const fs::path& data, const std::string& core,
                                                                const fs::path& rom, const fs::path& identity) {
    if (core == DS) {
        auto saves = data / "emulators" / DS / "saves";
        if (!dsi::kind(rom).empty()) {
            return {game_key(identity), dsi::save_files(saves, dsi::game_code(rom))};
        }
        return {game_key(identity), {saves / (stem(rom) + ".sav")}};
    }
    if (core == "rgds-play") {
        auto system = system_of(identity);
        if (system == "3ds") {
            return {system, {data / (TANUKI + "/savedata"), data / (TANUKI + "/extdata")}};
        }
        if (system == "switch") {
            return {system, {data / "emulators/rgds-play/switch/share/eden/nand/user/save"}};
        }
        if (system == "ps2") {
            auto cards = data / "emulators/rgds-play/home/Play Data Files/vfs";
            return {system, {cards / "mc0", cards / "mc1", ps2_cards(data)}};
        }
        if (system == "psp") {
            return {system, {data / "emulators/rgds-play/PSP/SAVEDATA"}};
        }
    }
    return {"", {}};
}

// A build without the "-<id>" of the updates and mods it ran with (3DS).
inline std::string engine_build(const std::string& build) {
    const auto id = build.size() > 17 ? build.substr(build.size() - 17) : "";
    return !id.empty() && id[0] == '-' && id.find_first_not_of("0123456789abcdef", 1) == std::string::npos
               ? build.substr(0, build.size() - 17)
               : build;
}

inline void keep_resume_point(const fs::path& data, const fs::path& state, const fs::path& folder,
                              const std::string& build) {
    auto last = folder / ".build";
    const bool present = is_file(state);
    std::optional<std::string> seen;
    if (is_file(last)) {
        seen = read_text(last);
        if (!seen) {
            throw_errno(last.string());
        }
    }
    if (present && !build.empty() && seen && !seen->empty() && *seen != build) {
        // The same engine with other updates or mods: pinned apart, so that trying mods pushes out no system update's.
        const bool content = engine_build(*seen) == engine_build(build);
        const std::string kind = content ? "content-" : "before-";
        const size_t keep = content ? KEEP_CONTENTS : KEEP_UPDATES;
        keep_copy(data, folder / (kind + build), {state}, 1, false);
        std::vector<fs::path> pinned;
        for (auto& e : fs::directory_iterator(folder)) {
            if (starts_with(e.path().filename().string(), kind)) {
                pinned.push_back(e.path());
            }
        }
        std::stable_sort(pinned.begin(), pinned.end(),
                         [](const fs::path& a, const fs::path& b) { return mtime_ns(a) < mtime_ns(b); });
        if (pinned.size() > keep) {
            for (size_t i = 0; i < pinned.size() - keep; i++) {
                remove_tree(pinned[i]);
            }
        }
    }
    if (present) {
        keep_copy(data, folder, {state}, KEEP_STATES, false);
    }
    // Without a point too: this start may leave the first one, and the next change has to know what it was made with.
    if (!build.empty() && (!seen || *seen != build)) {
        make_dirs(folder);
        std::ofstream out(last, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw_errno(last.string());
        }
        out << build;
        if (!out) {
            throw_errno(last.string());
        }
    }
}

// import_old_ds_save: a game with no DSCore save takes the newest one an earlier emulator left (a copy).
inline std::optional<fs::path> import_old_ds_save(const fs::path& data, const fs::path& rom) {
    static const std::pair<const char*, const char*> old[] = {{"emulators/drastic/backup", ".dsv"},
                                                              {"emulators/dsperate/saves", ".sav"},
                                                              {"emulators/nnddss/User/backup", ".sav"},
                                                              {"emulators/nnddss/User/backup", ".dsv"},
                                                              {"emulators/melonds/saves", ".sav"}};
    auto name = stem(rom);
    auto target = data / "emulators" / DS / "saves" / (name + ".sav");
    if (path_exists(target)) {
        return std::nullopt;
    }
    std::vector<fs::path> found = {rom.parent_path() / (name + ".sav"), rom.parent_path() / (name + ".dsv")};
    for (auto& [folder, ext] : old) {
        found.push_back(data / folder / (name + ext));
    }
    std::vector<fs::path> present;
    for (auto& p : found) {
        if (is_file(p)) {
            present.push_back(p);
        }
    }
    std::stable_sort(present.begin(), present.end(),
                     [](const fs::path& a, const fs::path& b) { return mtime_ns(a) > mtime_ns(b); });
    if (is_file(rom.parent_path() / (name + ".srm"))) {
        present.push_back(rom.parent_path() / (name + ".srm"));
    }
    static const std::string magic = "|-DESMUME SAVE-|";
    for (auto& path : present) {
        auto bytes = read_file(path);
        if (!bytes) {
            throw_errno(path.string());
        }
        if (ends_with(*bytes, magic)) {
            bytes->resize(bytes->size() >= 122 ? bytes->size() - 122 : 0);
        }
        if (bytes->empty() || std::all_of(bytes->begin(), bytes->end(), [&](char c) { return c == (*bytes)[0]; })) {
            continue; // never saved to
        }
        make_dirs(target.parent_path());
        auto pending = target.parent_path() / (target.filename().string() + ".importing");
        int fd = ::open(pending.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (fd < 0) {
            throw_errno(pending.string());
        }
        size_t done = 0;
        while (done < bytes->size()) {
            auto n = ::write(fd, bytes->data() + done, bytes->size() - done);
            if (n < 0 && errno == EINTR) {
                continue;
            }
            if (n < 0) {
                int code = errno;
                ::close(fd);
                throw_errno(pending.string(), code);
            }
            done += size_t(n);
        }
        ::fsync(fd);
        ::close(fd);
        if (::rename(pending.c_str(), target.c_str()) != 0) {
            throw_errno(pending.string());
        }
        std::cout << "Save history: imported " << path.string() << std::endl;
        return path;
    }
    return std::nullopt;
}

// save_guard.protect: before a launch. Never throws: an unwritable history must not stop anyone playing.
inline void protect(const fs::path& data, const std::string& core, const fs::path& rom, const fs::path& identity_in,
                    const std::string& build) {
    auto identity = identity_in.empty() ? rom : identity_in;
    try {
        if (core == DS && is_owner(data) && dsi::kind(rom).empty()) {
            import_old_ds_save(data, rom);
        }
        auto [name, paths] = game_saves(data, core, rom, identity);
        if (!name.empty()) {
            std::vector<fs::path> files;
            for (auto& p : paths) {
                for (auto& f : files_under(p)) {
                    files.push_back(f);
                }
            }
            keep_copy(data, data / HISTORY / name, files, KEEP_SAVES);
        }
        auto state = data / "library" / game_key(identity) / ("auto-" + core + ".dss");
        keep_resume_point(data, state, data / HISTORY / game_key(identity) / "resume", build);
    } catch (const std::exception& error) {
        std::cerr << "Save history: " << error.what() << std::endl;
    }
}
} // namespace save_guard

// emulators.launch_message: src/launcher/game_launch.hpp reads this file.
inline void launch_message(const fs::path& data, const std::string& message) {
    try {
        auto target = player_root(resolve(data)) / "emulators/rgds-play/launch-message.txt";
        make_dirs(target.parent_path());
        std::ofstream(target, std::ios::trunc) << message.substr(0, 90) << "\n";
    } catch (const std::exception&) {}
}

// ---- after playing together, and Automatic 3D resolution -----------------------------------------------------------

namespace together {
constexpr long long LONG_ENOUGH = 60; // seconds of play before a session counts

inline fs::path session_file(const fs::path& player, const fs::path& rom) {
    return player / "library" / game_key(rom) / "session.ini";
}

inline fs::path save_point(const fs::path& player, const std::string& core, const fs::path& rom) {
    return player / "library" / game_key(rom) / ("auto-" + core + ".dss");
}

// An older save point would undo what was won together, so the game starts over unless the player asked to continue
// (asked: the answer to the launcher's question).
inline bool starts_over(const fs::path& player, const std::string& core, const fs::path& rom, bool asked) {
    const auto file = session_file(player, rom), point = save_point(player, core, rom);
    const auto ended = parse_int(get(read_fields(file), "ended"));
    if (!ended || !is_file(point)) {
        return false;
    }
    if (*ended <= mtime_ns(point) / 1000000000) {
        unlink_missing_ok(file);
        return false;
    }
    return !asked;
}

// A session is over: when, unless the game saved a point during it. began and ended are wall times.
inline void remember(const fs::path& player, const std::string& core, const fs::path& rom, double began, double ended) {
    const auto point = save_point(player, core, rom);
    if (is_file(point) && double(mtime_ns(point)) / 1e9 >= began) {
        return;
    }
    const auto file = session_file(player, rom);
    make_dirs(file.parent_path());
    write_fields(file, OrderedFields{{"schema", "1"}, {"ended", std::to_string((long long)ended)}});
}

// Nearby lists a 3DS game that two consoles have played as one that works.
inline void mark_played(const fs::path& player, const std::string& id, double now) {
    const auto file = player / "nearby/played.tsv";
    const auto text = read_text(file).value_or("");
    for (auto& line : split_lines(text)) {
        if (line.substr(0, line.find('\t')) == id) {
            return;
        }
    }
    make_dirs(file.parent_path());
    atomic_write(file, text + id + "\t" + std::to_string((long long)now) + "\n");
}

// The end of a run that was started as a session and lasted long enough. A 3DS game's engine counts how long the two
// were connected (net: its .net file, written while its menu is up and as it ends): waiting alone is no session.
inline void finish(const fs::path& player, const std::string& core, const fs::path& rom, const std::string& wireless,
                   const Fields& net, double began, double ended) {
    const auto linked = parse_int(get(net, "linked"));
    if (!linked || *linked >= LONG_ENOUGH) {
        remember(player, core, rom, began, ended);
    }
    if (!wireless.empty() && linked && *linked >= LONG_ENOUGH) {
        mark_played(player, wireless, ended);
    }
}
} // namespace together

// The GPU driver counts its load only when asked to, and Automatic 3D resolution goes by it.
class GpuProfiling {
    std::vector<std::pair<fs::path, std::string>> before;

    static void write(const fs::path& path, const std::string& value) {
        std::ofstream out(path);
        if (!(out << value << std::flush)) {
            std::cerr << "GPU load: could not write " << path.string() << std::endl;
        }
    }

public:
    explicit GpuProfiling(bool wanted, const fs::path& driver = "/sys/bus/platform/drivers/panfrost") {
        std::error_code ec;
        for (fs::directory_iterator it(driver, ec), end; wanted && !ec && it != end; it.increment(ec)) {
            const auto file = it->path() / "profiling";
            if (const auto value = read_text(file)) {
                before.emplace_back(file, strip(*value));
                write(file, "1");
            }
        }
    }

    ~GpuProfiling() {
        for (auto& [file, value] : before) {
            write(file, value);
        }
    }

    GpuProfiling(const GpuProfiling&) = delete;
    GpuProfiling& operator=(const GpuProfiling&) = delete;
};

// ---- quick_resume.py ---------------------------------------------------------------------------------------------

namespace quick_resume {
inline void invalidate(const fs::path& player) {
    unlink_missing_ok(player / "resume/candidate.json");
}

inline void record_exit(const fs::path& player, const fs::path& rom, const std::string& core, double began) {
    invalidate(player);
    if (get(read_fields(device_root(player) / "experience.ini"), "quick_resume") != "1") {
        return;
    }
    auto p = player / "library" / game_key(rom) / ("auto-" + core + ".dss");
    if (!known_core(core) || !is_file(p) || mtime_seconds(p) < began) {
        return;
    }
    Json j;
    j["schema"] = 1;
    j["rom"] = resolve(rom).string();
    j["core"] = core;
    j["checkpoint"] = file_digest(p);
    j["rom_sha256"] = file_digest(rom);
    atomic_json(player / "resume/candidate.json", j);
}
} // namespace quick_resume

// ---- emulators.keep_last_frame -----------------------------------------------------------------------------------

inline std::optional<fs::path> keep_last_frame(const fs::path& data, const fs::path& player, const fs::path& rom,
                                               double since, const std::string& core) {
    auto folder = player / "library" / game_key(rom);
    auto target = folder / "last-frame.bmp";
    try {
        if (is_file(target) && mtime_seconds(target) >= since) {
            return target;
        }
        make_dirs(folder);
        auto pending = folder / ".last-frame.pending";
        auto source = data / "session/menu-background.bmp";
        if (is_file(source) && mtime_seconds(source) >= since) {
            copy_bytes(source, pending);
        } else {
            auto checkpoint = folder / ("auto-" + core + ".dss");
            if (core.empty() || !is_file(checkpoint) || mtime_seconds(checkpoint) < since) {
                return std::nullopt;
            }
            auto picture = state_thumbnail(checkpoint);
            if (!picture) {
                return std::nullopt;
            }
            std::ofstream out(pending, std::ios::binary | std::ios::trunc);
            if (!out) {
                throw_errno(pending.string());
            }
            out << *picture;
            out.close();
            if (!out) {
                throw_errno(pending.string());
            }
        }
        replace_file(pending, target);
        return target;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

// ---- direct_display.py -------------------------------------------------------------------------------------------

namespace direct_display {
inline const char* INIT_SCRIPT = "/etc/init.d/S49weston";
inline const char* SOCKET = "/var/run/wayland-0";
inline const char* MARKER = "/tmp/rgds-weston-stopped.json";
inline const char* LOCK = "/tmp/rgds-weston.lock";

inline bool available() {
    return !independent() && is_file(INIT_SCRIPT) && ::access(INIT_SCRIPT, X_OK) == 0;
}

inline std::vector<long> processes(const std::vector<std::string>& names) {
    std::vector<long> found;
    DIR* d = ::opendir("/proc");
    if (!d) {
        return found;
    }
    while (auto e = ::readdir(d)) {
        std::string pid = e->d_name;
        if (!is_digits(pid)) {
            continue;
        }
        auto comm = read_file(fs::path("/proc") / pid / "comm");
        auto st = read_file(fs::path("/proc") / pid / "stat");
        if (!comm || !st) {
            continue;
        }
        auto close = st->rfind(')');
        if (close == std::string::npos) {
            continue;
        }
        std::istringstream rest(st->substr(close + 1));
        std::string state;
        rest >> state;
        if (std::find(names.begin(), names.end(), strip(*comm)) != names.end() && state != "Z") {
            found.push_back(std::stol(pid));
        }
    }
    ::closedir(d);
    return found;
}

inline bool weston_running() {
    return !processes({"weston"}).empty();
}

inline bool ready() {
    struct stat st{};
    return ::stat(SOCKET, &st) == 0 && S_ISSOCK(st.st_mode) && weston_running() &&
           !processes({"weston-desktop-"}).empty();
}

inline bool wait_for(const std::function<bool()>& predicate, double timeout) {
    double deadline = monotonic() + timeout;
    while (!predicate()) {
        if (monotonic() > deadline) {
            return false;
        }
        sleep_seconds(.01);
    }
    return true;
}

// One stop/start at a time, and no SIGTERM half way (the guardian is the backstop).
struct Locked {
    FileLock lock{LOCK};
    sigset_t previous{};

    Locked() {
        sigset_t block;
        sigemptyset(&block);
        sigaddset(&block, SIGINT);
        sigaddset(&block, SIGTERM);
        ::pthread_sigmask(SIG_BLOCK, &block, &previous);
    }

    ~Locked() { ::pthread_sigmask(SIG_SETMASK, &previous, nullptr); }
};

inline Child init_script(const char* action, bool new_session) {
    static const Env environment = {{"HOME", "/"}, {"TERM", "linux"}, {"PATH", "/usr/sbin:/usr/bin:/sbin:/bin"}};
    SpawnOptions o;
    o.cwd = "/";
    o.env = &environment;
    o.preexec = [new_session] {
        int null = ::open("/dev/null", O_RDWR);
        if (null >= 0) {
            ::dup2(null, 0);
            ::dup2(null, 1);
            ::dup2(null, 2);
            if (null > 2) {
                ::close(null);
            }
        }
        if (new_session) {
            ::setsid();
        }
    };
    return Child::spawn({INIT_SCRIPT, action}, o);
}

inline double stop(double timeout = 3) {
    double began = monotonic();
    Locked hold;
    Json marker;
    marker["pid"] = (long long)::getpid();
    auto me = process_identity(::getpid());
    marker["start"] = me ? Json(*me) : Json();
    marker["stopped"] = wall_time();
    {
        std::ofstream out(MARKER, std::ios::trunc);
        if (!out) {
            throw_errno(MARKER);
        }
        out << json_dumps(marker) << "\n";
    }
    try {
        auto script = init_script("stop", false);
        if (!script.wait(5)) {
            script.kill();
            script.wait();
        }
    } catch (const OsError&) {}
    if (!wait_for([] { return !weston_running(); }, timeout)) {
        for (auto pid : processes({"weston"})) {
            ::kill(pid_t(pid), SIGKILL);
        }
        if (!wait_for([] { return !weston_running(); }, 1)) {
            throw OsError(EIO, "Weston did not stop");
        }
    }
    return monotonic() - began;
}

inline void start_locked(double timeout) {
    if (!weston_running()) {
        auto script = init_script("start", true);
        script.wait(5);
    }
    if (!wait_for(ready, timeout)) {
        throw OsError(EIO, "Weston did not come back within " + std::to_string(int(timeout)) + " seconds");
    }
    ::unlink(MARKER);
}

inline double start(double timeout = 10) {
    double began = monotonic();
    Locked hold;
    start_locked(timeout);
    return monotonic() - began;
}

inline double round3(double v) {
    return std::nearbyint(v * 1000) / 1000;
}

// direct_display.DirectDisplay: per runner, Weston stopped for a KMS engine and brought back once.
class DirectDisplay {
public:
    fs::path data;
    bool stopped = false;
    int gpu_resets = 0;
    Json timings = Json::Object{};

    explicit DirectDisplay(const fs::path& data) : data(data) {}

    // The display the engine will really use ("kms" or "wayland").
    std::string prepare(const std::string& wanted) {
        if (rgds_os()) {
            return wanted; // no Weston to stop or bring back
        }
        if (wanted == "kms" && !stopped) {
            try {
                timings["weston_stop_seconds"] = round3(stop());
                stopped = true;
                char line[128];
                std::snprintf(line, sizeof line, "Direct display: Weston stopped in %.2f s; the engine presents on KMS",
                              timings["weston_stop_seconds"].number());
                std::cout << line << std::endl;
            } catch (const std::exception& error) {
                std::cout << "Direct display unavailable, keeping Weston: " << error.what() << std::endl;
                restore();
                return "wayland";
            }
        } else if (wanted != "kms" && stopped) {
            restore();
        }
        return stopped ? "kms" : "wayland";
    }

    void restore() {
        if (!stopped && !path_exists(MARKER)) {
            return;
        }
        double exited = monotonic();
        try {
            timings["weston_start_seconds"] = round3(start());
            stopped = false;
        } catch (...) {
            write_timings(exited);
            throw;
        }
        write_timings(exited);
        char line[96];
        std::snprintf(line, sizeof line, "Direct display: Weston back in %.2f s",
                      timings["weston_start_seconds"].number());
        std::cout << line << std::endl;
    }

private:
    void write_timings(double exited) {
        timings["restored_monotonic"] = monotonic();
        timings["engine_exit_monotonic"] = exited;
        try {
            auto path = data / "session/direct-display.json";
            make_dirs(path.parent_path());
            std::ofstream(path, std::ios::trunc) << json_dumps(timings) << "\n";
        } catch (const std::exception&) {}
    }
};

// direct_display.use_wayland: undo a KMS plan when Weston could not be stopped.
inline void use_wayland(Env& env, const std::map<std::string, std::optional<std::string>>& wayland) {
    for (auto& [key, value] : wayland) {
        if (value) {
            env[key] = *value;
        } else {
            env.erase(key);
        }
    }
}
} // namespace direct_display

} // namespace rgds::run
