// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// What libpinmame's C++ wrapper takes from the standard library and this
// toolchain does not have, over the console's own calls. prepare.cmake puts
// these names in place of the std ones.
#pragma once
#include <sys/mutex.h>
#include <sys/thread.h>
#include <unistd.h>

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <mutex>         // lock_guard and unique_lock
#include <shared_mutex>  // shared_lock
#include <string>

namespace std {
using ::strtof;
using ::strtoll;
using ::strtoull;
inline long double strtold(const char* s, char** end) { return ::strtod(s, end); }
inline long long stoll(const string& s, size_t* used = nullptr, int base = 10) {
    char* end = nullptr;
    const long long value = ::strtoll(s.c_str(), &end, base);
    if (used) *used = size_t(end - s.c_str());
    return value;
}
}  // namespace std

namespace ps3pm {

class mutex {
public:
    mutex() {
        sys_mutex_attr_t attr;
        std::memset(&attr, 0, sizeof attr);
        attr.attr_protocol = SYS_MUTEX_PROTOCOL_PRIO;
        attr.attr_recursive = SYS_MUTEX_ATTR_NOT_RECURSIVE;
        attr.attr_pshared = SYS_MUTEX_ATTR_NOT_PSHARED;
        attr.attr_adaptive = SYS_MUTEX_ATTR_NOT_ADAPTIVE;
        sysMutexCreate(&id_, &attr);
    }
    ~mutex() { sysMutexDestroy(id_); }
    mutex(const mutex&) = delete;
    mutex& operator=(const mutex&) = delete;
    void lock() { sysMutexLock(id_, 0); }
    bool try_lock() { return sysMutexTryLock(id_) == 0; }
    void unlock() { sysMutexUnlock(id_); }
    // Readers take turns: two threads at most ever ask.
    void lock_shared() { lock(); }
    bool try_lock_shared() { return try_lock(); }
    void unlock_shared() { unlock(); }

private:
    sys_mutex_t id_{};
};

// Looks again every so often, so that nothing needs to be told.
class condition_variable {
public:
    void notify_all() {}
    void notify_one() {}
    template <class Lock, class Done> void wait(Lock& lock, Done done) {
        while (!done()) nap(lock);
    }
    template <class Lock, class Rep, class Period, class Done>
    bool wait_for(Lock& lock, std::chrono::duration<Rep, Period> time, Done done) {
        long long left = std::chrono::duration_cast<std::chrono::microseconds>(time).count();
        for (; !done(); left -= kNap) {
            if (left <= 0) return false;
            nap(lock);
        }
        return true;
    }

private:
    static constexpr int kNap = 100;  // microseconds
    template <class Lock> static void nap(Lock& lock) {
        lock.unlock();
        usleep(kNap);
        lock.lock();
    }
};

struct thread_id {
    u64 value = 0;
    bool operator==(const thread_id& o) const { return value == o.value; }
    bool operator!=(const thread_id& o) const { return value != o.value; }
};

inline thread_id this_thread_id() {
    sys_ppu_thread_t id = 0;
    sysThreadGetId(&id);
    return {u64(id)};
}

// One function of one number, which is all that is started.
class thread {
public:
    using id = thread_id;
    thread(int (*run)(int), int with) : run_(run), with_(with) {
        sysThreadCreate(&id_, &thread::enter, this, 1001, 0x100000, THREAD_JOINABLE, const_cast<char*>("pinmame"));
    }
    thread(const thread&) = delete;
    thread& operator=(const thread&) = delete;
    void join() {
        u64 result = 0;
        sysThreadJoin(id_, &result);
    }

private:
    static void enter(void* self) {
        thread& t = *static_cast<thread*>(self);
        t.run_(t.with_);
        sysThreadExit(0);
    }
    sys_ppu_thread_t id_{};
    int (*run_)(int);
    int with_;
};

}  // namespace ps3pm
