#pragma once
// The launcher's small helpers in rgds-run (docs/CPP_RUNTIME_PLAN.md, phase 4): `rgds-run <name> <the Python
// script's own arguments>`. What is ported here answers without an interpreter; anything else (an operation not
// ported, an argument this parser does not know, a system this code does not cover) runs the Python script itself,
// in this same process, with the same arguments, so the launcher never has to know which one answered.
//
//   rgds-run artwork index --data DATA --rom-dir DIR...            runtime/scraper.py (index only)
//   rgds-run device <action> --app APP --data DATA [--preview]     runtime/device_services.py
//   rgds-run files --data DATA [--status S] [--confirmed] <command> runtime/files.py
//   rgds-run microphone --data DATA [--record]                     runtime/microphone_test.py
//   rgds-run system <command> [value] --data DATA [...]             runtime/system_controls.py
#include "common.hpp"

#include <arpa/inet.h>
#include <dirent.h>
#include <glob.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/utsname.h>

namespace rgds::run::helpers {

// The Python script a helper name stands for.
inline std::optional<std::string> script_of(const std::string& name) {
    if (name == "artwork") {
        return "scraper.py";
    }
    if (name == "device") {
        return "device_services.py";
    }
    if (name == "files") {
        return "files.py";
    }
    if (name == "microphone") {
        return "microphone_test.py";
    }
    if (name == "screenshots") {
        return "screenshots.py";
    }
    if (name == "system") {
        return "system_controls.py";
    }
    return std::nullopt;
}

// The release folder: --app when the command names one, else the one this binary sits in (<app>/bin/rgds-run).
inline fs::path app_folder(int argc, char** argv) {
    for (int i = 2; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "--app" && i + 1 < argc) {
            return argv[i + 1];
        }
        if (starts_with(arg, "--app=")) {
            return arg.substr(6);
        }
    }
    char buffer[PATH_MAX];
#ifdef __linux__
    auto n = ::readlink("/proc/self/exe", buffer, sizeof buffer - 1);
    if (n > 0) {
        buffer[n] = '\0';
        return fs::path(buffer).parent_path().parent_path();
    }
#endif
    if (::realpath(argv[0], buffer)) {
        return fs::path(buffer).parent_path().parent_path();
    }
    return fs::current_path();
}

// Hand the command to the Python script: exec, so the pid, fds and environment are the launcher's as before.
[[noreturn]] inline void python(int argc, char** argv) {
    if (getenv_opt("RGDS_HELPERS_NO_PYTHON").value_or("") == "1") { // the tests: prove the C++ answered
        std::cerr << "rgds-run: " << argv[1] << " would run Python here" << std::endl;
        std::_Exit(99);
    }
    auto script = (app_folder(argc, argv) / "runtime" / *script_of(argv[1])).string();
    std::vector<std::string> args = {"python3", "-B", script};
    for (int i = 2; i < argc; i++) {
        args.push_back(argv[i]);
    }
    std::vector<char*> cargv;
    for (auto& s : args) {
        cargv.push_back(s.data());
    }
    cargv.push_back(nullptr);
    std::cout.flush();
    std::cerr.flush();
    ::execvp("python3", cargv.data());
    std::cerr << "rgds-run: python3: " << std::strerror(errno) << std::endl;
    std::_Exit(127);
}

// Thrown before anything is written when Python must answer instead.
struct Fallback : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// ---- system paths, with a root for the tests (RGDS_HELPERS_SYSROOT; never set on a handheld) ----------------------

inline fs::path sys(const std::string& absolute) {
    static const std::string root = getenv_opt("RGDS_HELPERS_SYSROOT").value_or("");
    return root.empty() ? fs::path(absolute) : fs::path(root + absolute);
}

inline bool host_linux() {
    if (auto forced = getenv_opt("RGDS_HELPERS_LINUX")) {
        return *forced == "1"; // the tests' stand-in for sys.platform
    }
#ifdef __linux__
    return true;
#else
    return false;
#endif
}

// ---- fields in file order (fields.read_fields gives a dict, which keeps it; write_fields writes in that order) -----

struct OrderedMap {
    OrderedFields items;

    void set(const std::string& key, const std::string& value) {
        for (auto& [k, v] : items) {
            if (k == key) {
                v = value;
                return;
            }
        }
        items.emplace_back(key, value);
    }

    void erase(const std::string& key) {
        items.erase(std::remove_if(items.begin(), items.end(), [&](auto& kv) { return kv.first == key; }), items.end());
    }

    bool has(const std::string& key) const {
        return std::any_of(items.begin(), items.end(), [&](auto& kv) { return kv.first == key; });
    }

    std::string get(const std::string& key, const std::string& fallback = "") const {
        for (auto& [k, v] : items) {
            if (k == key) {
                return v;
            }
        }
        return fallback;
    }
};

inline OrderedMap read_ordered(const fs::path& path) {
    OrderedMap map;
    auto text = read_text(path);
    if (!text) {
        return map;
    }
    for (auto& line : split_lines(*text)) {
        auto at = line.find('=');
        if (at != std::string::npos) {
            map.set(line.substr(0, at), line.substr(at + 1));
        }
    }
    return map;
}

// ---- running commands (subprocess.run) ----------------------------------------------------------------------------

struct Timeout : std::runtime_error {
    Timeout() : std::runtime_error("timed out") {}
};

struct Ran {
    int code = 0;
    std::string out;
};

// subprocess.run(args, capture_output=True, timeout=..., env=..., input=...): stdout captured, stderr dropped. Throws
// OsError when the program cannot start, Timeout (after killing it) when it runs too long.
inline Ran run_capture(const std::vector<std::string>& argv, double timeout = -1, const Env* env = nullptr,
                       const std::optional<std::string>& input = std::nullopt, bool keep_stdout = true) {
    int out[2], in[2] = {-1, -1}, report[2];
    if (::pipe(out) != 0 || ::pipe(report) != 0) {
        throw_errno("pipe");
    }
    if (input && ::pipe(in) != 0) {
        throw_errno("pipe");
    }
    ::fcntl(report[0], F_SETFD, FD_CLOEXEC);
    ::fcntl(report[1], F_SETFD, FD_CLOEXEC);
    std::vector<std::string> envs;
    std::vector<char*> envp;
    if (env) {
        for (auto& [k, v] : *env) {
            envs.push_back(k + "=" + v);
        }
        for (auto& e : envs) {
            envp.push_back(e.data());
        }
        envp.push_back(nullptr);
    }
    std::vector<std::string> args(argv);
    std::vector<char*> cargv;
    for (auto& a : args) {
        cargv.push_back(a.data());
    }
    cargv.push_back(nullptr);
    pid_t pid = ::fork();
    if (pid < 0) {
        throw_errno("fork");
    }
    if (pid == 0) {
        ::signal(SIGTERM, SIG_DFL);
        ::signal(SIGINT, SIG_DFL);
        ::signal(SIGPIPE, SIG_DFL);
        if (input) {
            ::dup2(in[0], 0);
            ::close(in[0]);
            ::close(in[1]);
        }
        ::dup2(out[1], 1);
        int none = ::open("/dev/null", O_WRONLY);
        if (none >= 0) {
            ::dup2(none, 2);
        }
        ::close(out[0]);
        ::close(out[1]);
        if (env) {
            std::string path = "/usr/sbin:/usr/bin:/sbin:/bin";
            for (auto& e : envs) {
                if (starts_with(e, "PATH=")) {
                    path = e.substr(5);
                }
            }
            if (std::strchr(cargv[0], '/')) {
                ::execve(cargv[0], cargv.data(), envp.data());
            } else {
                for (auto& dir : split(path, ':')) {
                    ::execve(((dir.empty() ? std::string(".") : dir) + "/" + cargv[0]).c_str(), cargv.data(),
                             envp.data());
                }
            }
        } else {
            ::execvp(cargv[0], cargv.data());
        }
        int code = errno;
        ::write(report[1], &code, sizeof code);
        ::_exit(127);
    }
    ::close(out[1]);
    ::close(report[1]);
    if (input) {
        ::close(in[0]);
    }
    int code = 0;
    ssize_t n;
    do {
        n = ::read(report[0], &code, sizeof code);
    } while (n < 0 && errno == EINTR);
    ::close(report[0]);
    if (n == sizeof code) {
        ::waitpid(pid, nullptr, 0);
        ::close(out[0]);
        if (input) {
            ::close(in[1]);
        }
        throw_errno(argv[0], code);
    }
    if (input) {
        ::signal(SIGPIPE, SIG_IGN);
        ::write(in[1], input->data(), input->size());
        ::close(in[1]);
    }
    Ran ran;
    double deadline = timeout < 0 ? -1 : monotonic() + timeout;
    char buffer[16384];
    bool timed_out = false;
    while (true) {
        int wait = -1;
        if (deadline >= 0) {
            double left = deadline - monotonic();
            if (left <= 0) {
                timed_out = true;
                break;
            }
            wait = int(left * 1000) + 1;
        }
        struct pollfd p = {out[0], POLLIN, 0};
        int r = ::poll(&p, 1, wait);
        if (r < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (r == 0) {
            continue;
        }
        auto got = ::read(out[0], buffer, sizeof buffer);
        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got <= 0) {
            break;
        }
        if (keep_stdout) {
            ran.out.append(buffer, size_t(got));
        }
    }
    ::close(out[0]);
    int status = 0;
    if (timed_out) {
        ::kill(pid, SIGKILL);
        ::waitpid(pid, &status, 0);
        throw Timeout();
    }
    // stdout closed: the program has ended or will; the deadline still holds for its exit.
    while (true) {
        pid_t r = ::waitpid(pid, &status, deadline < 0 ? 0 : WNOHANG);
        if (r == pid) {
            break;
        }
        if (r < 0 && errno != EINTR) {
            break;
        }
        if (deadline >= 0 && monotonic() >= deadline) {
            ::kill(pid, SIGKILL);
            ::waitpid(pid, &status, 0);
            throw Timeout();
        }
        if (deadline >= 0) {
            sleep_seconds(0.002);
        }
    }
    ran.code = Child::decode(status);
    return ran;
}

// shutil.which: the first executable regular file named so on PATH (or on `path`).
inline std::optional<std::string> which(const std::string& name,
                                        const std::optional<std::string>& path = std::nullopt) {
    auto search = path ? *path : getenv_opt("PATH").value_or("/usr/bin:/bin");
    for (auto& dir : split(search, ':')) {
        auto candidate = (dir.empty() ? std::string(".") : dir) + "/" + name;
        struct stat st{};
        if (::stat(candidate.c_str(), &st) == 0 && S_ISREG(st.st_mode) && ::access(candidate.c_str(), X_OK) == 0) {
            return candidate;
        }
    }
    return std::nullopt;
}

// audio.clean_environment
inline Env clean_environment() {
    auto env = current_environment();
    env.erase("LD_PRELOAD");
    env.erase("LD_LIBRARY_PATH");
    return env;
}

// SIGTERM/SIGINT as Python's handler-raised KeyboardInterrupt: a flag the operations look at.
inline volatile sig_atomic_t& cancelled_flag() {
    static volatile sig_atomic_t flag = 0;
    return flag;
}

inline void on_cancel(int) {
    cancelled_flag() = 1;
}

struct Cancelled : std::runtime_error {
    Cancelled() : std::runtime_error("cancelled") {}
};

inline void check_cancelled() {
    if (cancelled_flag()) {
        throw Cancelled();
    }
}

// glob.glob + sorted
inline std::vector<std::string> glob_paths(const std::string& pattern) {
    std::vector<std::string> out;
    glob_t g{};
    if (::glob(pattern.c_str(), 0, nullptr, &g) == 0) {
        for (size_t i = 0; i < g.gl_pathc; i++) {
            out.push_back(g.gl_pathv[i]);
        }
    }
    ::globfree(&g);
    std::sort(out.begin(), out.end());
    return out;
}

// Python's f"{x:.1f}"
inline std::string fixed1(double x) {
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.1f", x);
    return buffer;
}

} // namespace rgds::run::helpers

#include "helpers_artwork.hpp"
#include "helpers_device.hpp"
#include "helpers_files.hpp"
#include "helpers_microphone.hpp"
#include "helpers_screenshots.hpp"
#include "helpers_system.hpp"

namespace rgds::run::helpers {

// rgds-run <helper> <args>: nullopt when argv[1] is not a helper's name.
inline std::optional<int> main(int argc, char** argv) {
    if (argc < 2 || !script_of(argv[1])) {
        return std::nullopt;
    }
    std::string name = argv[1];
    try {
        if (name == "artwork") {
            return artwork::main(argc, argv);
        }
        if (name == "device") {
            return device::main(argc, argv);
        }
        if (name == "files") {
            return files::main(argc, argv);
        }
        if (name == "microphone") {
            return microphone::main(argc, argv);
        }
        if (name == "screenshots") {
            return screenshots::main(argc, argv);
        }
        if (name == "system") {
            return system::main(argc, argv);
        }
    } catch (const Fallback& reason) {
        if (getenv_opt("RGDS_HELPERS_NO_PYTHON").value_or("") == "1") {
            std::cerr << "rgds-run: " << name << ": " << reason.what() << std::endl; // what the tests are told
        }
        python(argc, argv);
    }
    return std::nullopt;
}

} // namespace rgds::run::helpers
