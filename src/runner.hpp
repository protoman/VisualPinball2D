// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// Steps a game on a second processor core, while the frame before is drawn.
#pragma once
#ifdef __PPU__
#include <SDL.h>
#include "game.hpp"
#include "ps3/thread.hpp"

class Runner {
public:
    Runner() { thread_.start(&Runner::run, this, "game", 0x100000); }
    ~Runner() {
        if (!thread_.running()) return;
        quit_ = true;
        go_.post();
        thread_.join();
    }
    Runner(const Runner&) = delete;
    Runner& operator=(const Runner&) = delete;

    // The game is the runner's until wait() returns.
    void start(Game& game, int steps) {
        game_ = &game;
        steps_ = steps;
        if (thread_.running()) go_.post();
        else step();
    }
    // Returns how long the steps took, in performance counts.
    Uint64 wait() {
        if (thread_.running()) done_.wait();
        return spent_;
    }

private:
    void step() {
        const Uint64 started = SDL_GetPerformanceCounter();
        for (int i = 0; i < steps_; ++i) game_->step();
        spent_ = SDL_GetPerformanceCounter() - started;
    }
    static void run(void* self) {
        Runner& r = *static_cast<Runner*>(self);
        for (;;) {
            r.go_.wait();
            if (r.quit_) return;
            r.step();
            r.done_.post();
        }
    }

    ps3::Signal go_, done_;  // which also order what is written between them
    ps3::Thread thread_;
    Game* game_ = nullptr;
    int steps_ = 0;
    bool quit_ = false;
    Uint64 spent_ = 0;
};
#else
#include <condition_variable>
#include <mutex>
#include <thread>
#include <SDL.h>
#include "game.hpp"

class Runner {
public:
    Runner() {
        if (SDL_GetCPUCount() > 1) thread_ = std::thread([this] { run(); });
    }
    ~Runner() {
        if (!thread_.joinable()) return;
        {
            const std::lock_guard<std::mutex> hold(lock_);
            quit_ = true;
        }
        wake_.notify_all();
        thread_.join();
    }
    Runner(const Runner&) = delete;
    Runner& operator=(const Runner&) = delete;

    // The game is the runner's until wait() returns.
    void start(Game& game, int steps) {
        if (!thread_.joinable()) {
            step(game, steps);
            return;
        }
        {
            const std::lock_guard<std::mutex> hold(lock_);
            game_ = &game;
            steps_ = steps;
        }
        wake_.notify_all();
    }
    // Returns how long the steps took, in performance counts.
    Uint64 wait() {
        std::unique_lock<std::mutex> hold(lock_);
        wake_.wait(hold, [this] { return !game_; });
        return spent_;
    }

private:
    void step(Game& game, int steps) {
        const Uint64 started = SDL_GetPerformanceCounter();
        for (int i = 0; i < steps; ++i) game.step();
        spent_ = SDL_GetPerformanceCounter() - started;
    }
    void run() {
        std::unique_lock<std::mutex> hold(lock_);
        while (true) {
            wake_.wait(hold, [this] { return quit_ || game_; });
            if (quit_) return;
            hold.unlock();
            step(*game_, steps_);
            hold.lock();
            game_ = nullptr;
            wake_.notify_all();
        }
    }

    std::mutex lock_;
    std::condition_variable wake_;
    Game* game_ = nullptr;  // set while there are steps to do
    int steps_ = 0;
    Uint64 spent_ = 0;
    bool quit_ = false;
    std::thread thread_;
};
#endif
