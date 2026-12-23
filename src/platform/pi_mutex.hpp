// SPDX-License-Identifier: GPL-3.0-or-later
// A mutex, and its condition, for what a game's threads share with a thread of ours at a low priority. DSCore runs at
// real-time priority and RG DS OS never makes such threads give way, so with a plain mutex the low one can be put off
// its processor while it holds the lock, and the game then waits for as long as other real-time work goes on. Here
// whoever holds the lock runs at the priority of whoever waits for it.
#pragma once
#include <pthread.h>

#include <cerrno>
#include <chrono>
#include <ctime>
#include <mutex>

namespace rgds {

class PiMutex {
public:
    PiMutex() {
        pthread_mutexattr_t how;
        pthread_mutexattr_init(&how);
        pthread_mutexattr_setprotocol(&how, PTHREAD_PRIO_INHERIT);
        if (pthread_mutex_init(&mutex_, &how) != 0) {
            pthread_mutex_init(&mutex_, nullptr); // a kernel without it
        }
        pthread_mutexattr_destroy(&how);
    }

    ~PiMutex() { pthread_mutex_destroy(&mutex_); }

    PiMutex(const PiMutex&) = delete;
    PiMutex& operator=(const PiMutex&) = delete;

    void lock() { pthread_mutex_lock(&mutex_); }

    void unlock() { pthread_mutex_unlock(&mutex_); }

    pthread_mutex_t* native() { return &mutex_; }

private:
    pthread_mutex_t mutex_;
};

class PiCondition {
public:
    ~PiCondition() { pthread_cond_destroy(&condition_); }

    void notify_all() { pthread_cond_broadcast(&condition_); }

    // May return early; the callers look again anyway.
    void wait_for(std::unique_lock<PiMutex>& hold, std::chrono::milliseconds time) {
        timespec until{};
        clock_gettime(CLOCK_REALTIME, &until);
        const long ns = until.tv_nsec + long(time.count() % 1000) * 1000000;
        until.tv_sec += time_t(time.count() / 1000) + ns / 1000000000;
        until.tv_nsec = ns % 1000000000;
        pthread_cond_timedwait(&condition_, hold.mutex()->native(), &until);
    }

private:
    pthread_cond_t condition_ = PTHREAD_COND_INITIALIZER;
};

} // namespace rgds
