// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// Threads and signals of the console's own. Its SDL gives every thread 16 KB of
// stack, which the table scripts, and unpacking a sound, go far beyond.
#pragma once
#include <sys/sem.h>
#include <sys/thread.h>
#include <cstring>

namespace ps3 {

// Counts up when posted; waiting takes one, and sleeps while there is none.
class Signal {
public:
    Signal() {
        sys_sem_attr_t attr;
        std::memset(&attr, 0, sizeof attr);
        attr.attr_protocol = SYS_SEM_ATTR_PROTOCOL;
        attr.attr_pshared = SYS_SEM_ATTR_PSHARED;
        made_ = sysSemCreate(&sem_, &attr, 0, 1 << 16) == 0;
    }
    ~Signal() {
        if (made_) sysSemDestroy(sem_);
    }
    Signal(const Signal&) = delete;
    Signal& operator=(const Signal&) = delete;
    void post() { sysSemPost(sem_, 1); }
    void wait() { sysSemWait(sem_, 0); }

private:
    sys_sem_t sem_{};
    bool made_ = false;
};

class Thread {
public:
    // False if there is none to be had.
    bool start(void (*run)(void*), void* with, const char* name, size_t stack) {
        run_ = run;
        with_ = with;
        running_ = sysThreadCreate(&id_, &Thread::enter, this, 1001, stack, THREAD_JOINABLE,
                                   const_cast<char*>(name)) == 0;
        return running_;
    }
    bool running() const { return running_; }
    void join() {
        u64 result = 0;
        if (running_) sysThreadJoin(id_, &result);
        running_ = false;
    }

private:
    static void enter(void* self) {
        Thread& t = *static_cast<Thread*>(self);
        t.run_(t.with_);
        sysThreadExit(0);
    }

    sys_ppu_thread_t id_{};
    void (*run_)(void*) = nullptr;
    void* with_ = nullptr;
    bool running_ = false;
};

}  // namespace ps3
