#pragma once
// rgds-run microphone: runtime/microphone_test.py. Streams the microphone's levels to the launcher ("level peak dB"
// lines, ten a second); with --record (the sound toy) a line "rec" and then raw mono PCM16 at 16 kHz on stdout for at
// most RECORD_SECONDS. Nothing is kept: no audio is written anywhere.
#include "common.hpp"

#include <cfenv>
#include <regex>

namespace rgds::run::helpers::microphone {

constexpr double RECORD_SECONDS = 11; // the toy stops at 10 s; a little more so its own stop always comes first
constexpr int MIC_GAIN = 4;           // audio.MIC_GAIN

// audio.capture_device
inline std::string capture_device() {
    return is_file(sys("/run/rgds/audio-capture.conf")) ? "rgds_mic" : "plughw:0,0";
}

// audio.microphone_levels: open the RK817's capture path on RG DS OS (mainline starts it at -95 dB).
inline void microphone_levels() {
    auto conf = read_text(sys("/run/rgds/audio-capture.conf"));
    if (!conf) {
        return;
    }
    std::smatch found;
    if (!std::regex_search(*conf, found, std::regex("hw:(\\d+),0"))) {
        return;
    }
    auto card = found[1].str();
    auto env = clean_environment();
    for (auto [control, value] : std::vector<std::pair<std::string, std::string>>{
             {"Master Capture Volume", "255,255"},
             {"Mic Capture Gain", std::to_string(MIC_GAIN) + "," + std::to_string(MIC_GAIN)}}) {
        try {
            run_capture({"amixer", "-q", "-c", card, "cset", "name=" + control, value}, 2, &env, std::nullopt, false);
        } catch (const std::exception& error) {
            std::cerr << "Microphone levels: " << error.what() << std::endl;
        }
    }
}

// microphone_test.levels: (level, peak, dB) for 16-bit little-endian samples, the ADC's DC offset removed.
inline std::array<long long, 3> levels(const std::string& pcm) {
    size_t n = pcm.size() / 2;
    if (n == 0) {
        return {0, 0, -60};
    }
    std::vector<int> samples(n);
    long long total = 0;
    for (size_t i = 0; i < n; i++) {
        samples[i] = int16_t(uint16_t(uint8_t(pcm[2 * i])) | uint16_t(uint8_t(pcm[2 * i + 1])) << 8);
        total += samples[i];
    }
    double mean = double(total) / double(n);
    double peak = 0, squares = 0;
    for (int v : samples) {
        peak = std::max(peak, std::fabs(v - mean));
    }
    for (int v : samples) {
        squares += (v - mean) * (v - mean);
    }
    peak /= 32768;
    double rms = std::sqrt(squares / double(n)) / 32768;
    double db = std::max(-60.0, std::min(0.0, 20 * std::log10(std::max(rms, 1e-9))));
    double peak_db = std::max(-60.0, std::min(0.0, 20 * std::log10(std::max(peak, 1e-9))));
    std::fesetround(FE_TONEAREST); // Python's round(): half to even
    return {(long long)std::nearbyint((db + 60) * 100 / 60), (long long)std::nearbyint((peak_db + 60) * 100 / 60),
            (long long)std::nearbyint(db)};
}

// Popen(argv, stdout=PIPE, stderr=DEVNULL, env=env): Child::spawn would mix stderr into the samples.
inline Child spawn_reader(const std::vector<std::string>& argv, const Env& env) {
    int out[2];
    if (::pipe(out) != 0) {
        throw_errno("pipe");
    }
    std::vector<std::string> envs, args(argv);
    for (auto& [k, v] : env) {
        envs.push_back(k + "=" + v);
    }
    std::vector<char*> envp, cargv;
    for (auto& e : envs) {
        envp.push_back(e.data());
    }
    envp.push_back(nullptr);
    for (auto& a : args) {
        cargv.push_back(a.data());
    }
    cargv.push_back(nullptr);
    std::string path = env_get(env, "PATH", "/usr/sbin:/usr/bin:/sbin:/bin");
    pid_t pid = ::fork();
    if (pid < 0) {
        throw_errno("fork");
    }
    if (pid == 0) {
        ::signal(SIGTERM, SIG_DFL);
        ::signal(SIGINT, SIG_DFL);
        ::signal(SIGPIPE, SIG_DFL);
        ::dup2(out[1], 1);
        int none = ::open("/dev/null", O_WRONLY);
        if (none >= 0) {
            ::dup2(none, 2);
        }
        ::close(out[0]);
        ::close(out[1]);
        for (auto& dir : split(path, ':')) {
            ::execve(((dir.empty() ? std::string(".") : dir) + "/" + cargv[0]).c_str(), cargv.data(), envp.data());
        }
        ::_exit(127);
    }
    ::close(out[1]);
    ::fcntl(out[0], F_SETFD, FD_CLOEXEC);
    Child child(pid);
    child.stdout_fd = out[0];
    return child;
}

struct Unavailable : std::runtime_error {
    Unavailable(const std::string& w) : std::runtime_error(w) {}
};

inline bool say(const std::string& line) {
    std::string text = line + "\n";
    return ::write(1, text.data(), text.size()) == ssize_t(text.size());
}

inline void run(const fs::path& data, bool record) {
    std::optional<Json> owner;
    try {
        owner = read_record(data / "session/core.json");
    } catch (const LaunchError& e) {
        throw Unavailable(e.what());
    }
    if (owner && process_identity(long(owner->find("pid")->integer())) == owner->string_or("start")) {
        say("busy");
        return;
    }
    ::signal(SIGTERM, on_cancel);
    ::signal(SIGINT, on_cancel);
    ::signal(SIGPIPE, SIG_IGN);
    pid_t parent = ::getppid();
    std::optional<Child> capture;
    auto finish = [&]() {
        if (!capture) {
            return;
        }
        capture->terminate();
        if (!capture->wait(1)) {
            capture->kill();
            capture->wait();
        }
        if (capture->stdout_fd >= 0) {
            ::close(capture->stdout_fd);
        }
        capture.reset();
    };
    try {
        microphone_levels();
        auto env = clean_environment();
        capture = spawn_reader(
            {"arecord", "-q", "-D", capture_device(), "-t", "raw", "-f", "S16_LE", "-r", "16000", "-c", "1"}, env);
        int fd = capture->stdout_fd;
        ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
        std::string pending;
        double started = monotonic(), last = started;
        bool streaming = false;
        char chunk[4096];
        while (!cancelled_flag() && ::getppid() == parent) {
            if (record && monotonic() - started > RECORD_SECONDS) {
                break;
            }
            struct pollfd p = {fd, POLLIN, 0};
            int ready = ::poll(&p, 1, 100);
            if (ready > 0) {
                auto n = ::read(fd, chunk, sizeof chunk);
                if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
                    continue;
                }
                if (n <= 0) {
                    throw Unavailable("Capture stopped");
                }
                last = monotonic();
                if (record) {
                    if (!streaming) { // only once sound arrives, so a dead device still answers "unavailable"
                        if (!say("rec")) {
                            throw Unavailable("closed");
                        }
                        streaming = true;
                    }
                    size_t done = 0;
                    while (done < size_t(n)) {
                        auto w = ::write(1, chunk + done, size_t(n) - done);
                        if (w < 0 && errno == EINTR) {
                            continue;
                        }
                        if (w < 0) {
                            throw Unavailable("closed");
                        }
                        done += size_t(w);
                    }
                    continue;
                }
                pending.append(chunk, size_t(n));
                while (pending.size() >= 1600) {
                    auto l = levels(pending.substr(0, 1600));
                    if (!say(std::to_string(l[0]) + " " + std::to_string(l[1]) + " " + std::to_string(l[2]))) {
                        throw Unavailable("closed");
                    }
                    pending.erase(0, 1600);
                    last = monotonic();
                }
            }
            if (monotonic() - last > 3) {
                throw Unavailable("No capture samples");
            }
        }
    } catch (const Unavailable&) {
        say("unavailable");
    } catch (const OsError&) {
        say("unavailable");
    }
    finish();
}

inline int main(int argc, char** argv) {
    std::optional<fs::path> data;
    bool record = false;
    for (int i = 2; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "--data" && i + 1 < argc) {
            data = argv[++i];
        } else if (starts_with(arg, "--data=")) {
            data = arg.substr(7);
        } else if (arg == "--record") {
            record = true;
        } else {
            throw Fallback(arg);
        }
    }
    if (!data) {
        throw Fallback("--data");
    }
    try {
        run(path_text(*data), record);
    } catch (const std::exception&) {
        say("unavailable");
    }
    return 0;
}

} // namespace rgds::run::helpers::microphone
