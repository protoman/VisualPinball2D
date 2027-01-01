// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// A lock: std::mutex, but for the PS3, whose C++ library has none.
#pragma once
#include <mutex>
#ifdef __PPU__
#include <SDL.h>

class Lock {
public:
    Lock() : held_(SDL_CreateMutex()) {}
    ~Lock() { SDL_DestroyMutex(held_); }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
    void lock() { SDL_LockMutex(held_); }
    void unlock() { SDL_UnlockMutex(held_); }

private:
    SDL_mutex* held_;
};
#else
using Lock = std::mutex;
#endif
