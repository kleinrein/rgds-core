// SPDX-License-Identifier: GPL-3.0-or-later
// A program on a pseudo-terminal: started in its own session with the terminal as its controlling tty, read and
// written without blocking, resized with TIOCSWINSZ, hung up when the app ends.
#pragma once
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#include <vector>

namespace term {

class Pty {
public:
    Pty() = default;
    Pty(const Pty&) = delete;
    Pty& operator=(const Pty&) = delete;

    ~Pty() { hang_up(); }

    // Starts argv[0] (a path, or a name found on PATH) with `env` (NAME=value) on a new terminal of cols x rows.
    // False with `error` set when it could not be started.
    bool start(const std::vector<std::string>& argv, const std::vector<std::string>& env, const std::string& cwd,
               int cols, int rows, std::string& error) {
        hang_up();
        if (argv.empty()) {
            error = "nothing to run";
            return false;
        }
        const std::string program = find_program(argv[0], env);
        if (program.empty()) {
            error = argv[0] + ": not found";
            return false;
        }
        int master = posix_openpt(O_RDWR | O_NOCTTY);
        if (master < 0 || grantpt(master) != 0 || unlockpt(master) != 0) {
            error = std::string("no pseudo-terminal: ") + std::strerror(errno);
            if (master >= 0) {
                ::close(master);
            }
            return false;
        }
        const char* name = ptsname(master);
        if (!name) {
            error = std::string("no pseudo-terminal name: ") + std::strerror(errno);
            ::close(master);
            return false;
        }
        const std::string slave_name = name;
        // Everything the child needs is made before fork: after it only async-signal-safe calls are allowed (the
        // kit has threads).
        std::vector<char*> args, envp;
        for (const auto& a : argv) {
            args.push_back(const_cast<char*>(a.c_str()));
        }
        args.push_back(nullptr);
        for (const auto& e : env) {
            envp.push_back(const_cast<char*>(e.c_str()));
        }
        envp.push_back(nullptr);
        winsize size{};
        size.ws_col = static_cast<unsigned short>(cols);
        size.ws_row = static_cast<unsigned short>(rows);

        pid_t pid = fork();
        if (pid < 0) {
            error = std::string("fork: ") + std::strerror(errno);
            ::close(master);
            return false;
        }
        if (pid == 0) {
            // The child: default signals (the kit catches SIGTERM and may ignore SIGPIPE), nothing blocked.
            sigset_t none;
            sigemptyset(&none);
            sigprocmask(SIG_SETMASK, &none, nullptr);
            for (int s = 1; s < 32; s++) {
                if (s != SIGKILL && s != SIGSTOP) {
                    signal(s, SIG_DFL);
                }
            }
            setsid();
            int slave = ::open(slave_name.c_str(), O_RDWR);
            if (slave < 0) {
                _exit(126);
            }
            ioctl(slave, TIOCSCTTY, 0);
            ioctl(slave, TIOCSWINSZ, &size);
            termios t{};
            if (tcgetattr(slave, &t) == 0) {
                t.c_iflag |= ICRNL | IXON;
#ifdef IUTF8
                t.c_iflag |= IUTF8;
#endif
                t.c_oflag |= OPOST | ONLCR;
                t.c_lflag |= ISIG | ICANON | ECHO | ECHOE | ECHOK | IEXTEN;
                t.c_cc[VERASE] = 0x7f;
                tcsetattr(slave, TCSANOW, &t);
            }
            dup2(slave, 0);
            dup2(slave, 1);
            dup2(slave, 2);
            for (int fd = 3; fd < 1024; fd++) {
                ::close(fd);
            }
            if (!cwd.empty() && chdir(cwd.c_str()) != 0) {
                (void)chdir("/");
            }
            execve(program.c_str(), args.data(), envp.data());
            _exit(127);
        }
        fcntl(master, F_SETFL, fcntl(master, F_GETFL) | O_NONBLOCK);
        fcntl(master, F_SETFD, FD_CLOEXEC);
        fd_ = master;
        pid_ = pid;
        exit_status_ = -1;
        return true;
    }

    int fd() const { return fd_; }

    bool running() const { return pid_ > 0; }

    // Reads what is there (at most `limit` bytes) into `out`. False once the program's side has closed.
    bool read(std::string& out, size_t limit = 1 << 18) {
        if (fd_ < 0) {
            return false;
        }
        char buf[16384];
        while (out.size() < limit) {
            ssize_t n = ::read(fd_, buf, sizeof(buf));
            if (n > 0) {
                out.append(buf, size_t(n));
                continue;
            }
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                return true;
            }
            if (n < 0 && errno == EINTR) {
                continue;
            }
            return false; // 0 or EIO: every holder of the terminal closed it
        }
        return true;
    }

    // Queues bytes for the program; flush() sends what the terminal takes now.
    void write(const std::string& s) { outbox_ += s; }

    bool pending() const { return !outbox_.empty(); }

    void flush() {
        while (fd_ >= 0 && !outbox_.empty()) {
            ssize_t n = ::write(fd_, outbox_.data(), outbox_.size());
            if (n > 0) {
                outbox_.erase(0, size_t(n));
            } else if (n < 0 && errno == EINTR) {
                continue;
            } else {
                if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
                    outbox_.clear();
                }
                return;
            }
        }
    }

    void resize(int cols, int rows) {
        if (fd_ < 0) {
            return;
        }
        winsize size{};
        size.ws_col = static_cast<unsigned short>(cols);
        size.ws_row = static_cast<unsigned short>(rows);
        ioctl(fd_, TIOCSWINSZ, &size);
    }

    // Reaps the program if it ended: true once it has (exit_status() then says how).
    bool reap() {
        if (pid_ <= 0) {
            return true;
        }
        int status = 0;
        pid_t r = waitpid(pid_, &status, WNOHANG);
        if (r == pid_) {
            exit_status_ = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
            pid_ = -1;
            return true;
        }
        return r < 0;
    }

    int exit_status() const { return exit_status_; }

    // Closes the terminal and hangs up the program's session (SIGHUP, then SIGKILL if it lingers).
    void hang_up() {
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
        outbox_.clear();
        if (pid_ > 0) {
            kill(-pid_, SIGHUP);
            kill(pid_, SIGHUP);
            for (int i = 0; i < 20 && pid_ > 0; i++) {
                if (reap()) {
                    break;
                }
                usleep(10000);
            }
            if (pid_ > 0) {
                kill(-pid_, SIGKILL);
                kill(pid_, SIGKILL);
                waitpid(pid_, nullptr, 0);
                pid_ = -1;
            }
        }
    }

    // argv[0] as a path to run: as it is when it has a '/', else the first match on PATH (from `env`, or the app's).
    static std::string find_program(const std::string& name, const std::vector<std::string>& env) {
        if (name.find('/') != std::string::npos) {
            return access(name.c_str(), X_OK) == 0 ? name : "";
        }
        std::string path;
        for (const auto& e : env) {
            if (e.rfind("PATH=", 0) == 0) {
                path = e.substr(5);
            }
        }
        if (path.empty()) {
            const char* p = std::getenv("PATH");
            path = p ? p : "/usr/bin:/bin:/usr/sbin:/sbin";
        }
        size_t start = 0;
        while (start <= path.size()) {
            size_t end = path.find(':', start);
            if (end == std::string::npos) {
                end = path.size();
            }
            std::string dir = path.substr(start, end - start);
            if (!dir.empty()) {
                std::string full = dir;
                full += '/';
                full += name;
                struct stat st{};
                if (stat(full.c_str(), &st) == 0 && S_ISREG(st.st_mode) && access(full.c_str(), X_OK) == 0) {
                    return full;
                }
            }
            start = end + 1;
        }
        return "";
    }

private:
    int fd_ = -1;
    pid_t pid_ = -1;
    int exit_status_ = -1;
    std::string outbox_;
};

} // namespace term
