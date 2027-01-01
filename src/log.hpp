// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// A log that is still there after the machine froze, and a guard that leaves
// before memory runs out: with no swap, a full memory stops a small computer
// altogether.
#pragma once
#include <SDL.h>
#ifdef __PPU__
#include <malloc.h>
#endif
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#ifdef __linux__
#include <unistd.h>
#endif
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#ifdef __GLIBC__
#include <csignal>
#include <execinfo.h>
#endif

namespace logfile {
constexpr int kOutOfMemory = 3;  // the exit status when the guard steps in

inline FILE* file = nullptr;
inline std::string stage = "starting";  // what was being done, for the guard
inline std::string marker;              // left behind when the guard stepped in

// A figure of /proc, in kB; -1 where there is none.
inline long figure(const char* path, const char* name) {
    FILE* f = std::fopen(path, "r");
    if (!f) return -1;
    char line[256];
    long value = -1;
    const size_t length = std::strlen(name);
    while (value < 0 && std::fgets(line, sizeof line, f))
        if (!std::strncmp(line, name, length)) value = std::atol(line + length);
    std::fclose(f);
    return value;
}
#ifdef _WIN32
// Windows pages to disk by itself, so only the figures are wanted.
inline MEMORYSTATUSEX memory() {
    MEMORYSTATUSEX status = {};
    status.dwLength = sizeof status;
    GlobalMemoryStatusEx(&status);
    return status;
}
inline long used() { return 0; }
inline long free() { return long(memory().ullAvailPhys >> 20); }
inline long total() { return long(memory().ullTotalPhys >> 20); }
inline long swap() { return long(memory().ullAvailPageFile >> 20); }
#elif defined(__PPU__)
// The console gives a program about 200 of its 256 MB, and says nothing of what
// is left.
inline long used() { return long(static_cast<unsigned>(mallinfo().uordblks) >> 20); }  // of the heap
inline long free() { return -1; }
inline long total() { return 256; }
inline long swap() { return 0; }
#else
inline long used() { return figure("/proc/self/status", "VmRSS:") / 1024; }          // MB
inline long free() { return figure("/proc/meminfo", "MemAvailable:") / 1024; }       // MB
inline long total() { return figure("/proc/meminfo", "MemTotal:") / 1024; }          // MB
inline long swap() { return figure("/proc/meminfo", "SwapFree:") / 1024; }           // MB
#endif

// A line with the time and the memory, on disk before it returns.
inline void line(const char* format, ...) {
    if (!file) return;
    char text[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof text, format, args);
    va_end(args);
    std::fprintf(file, "%8.1fs  used %4ld MB  free %4ld MB  swap free %4ld MB  %s\n", SDL_GetTicks() / 1000.0, used(),
                 free(), swap(), text);
    std::fflush(file);
#ifdef __linux__
    fsync(fileno(file));
#endif
}

// The least memory to leave free: enough for the system to go on.
inline long reserve() {
    if (const char* set = std::getenv("VXPINBALL_RESERVE_MB")) return std::atol(set);
    const long tenth = total() / 10;
    return tenth > 96 ? 96 : tenth;
}

inline int watch(void*) {
    const long least = reserve();
    constexpr long kBare = 30;        // MB of memory itself
    constexpr Uint32 kPatience = 5000;  // ms it may stay below that
    Uint32 bareSince = 0;
    for (;;) {
        const long left = free();
        // Swap counts as room. Memory itself may dip to nothing for a moment
        // while things move there; if it stays so, they are only going to and
        // fro.
        const long room = left + (swap() > 0 ? swap() : 0);
        if (left < 0 || left >= kBare) bareSince = 0;
        else if (!bareSince) bareSince = SDL_GetTicks() | 1;
        if (left >= 0 && (room < least || (bareSince && SDL_GetTicks() - bareSince > kPatience))) {
#ifdef __linux__
            alarm(5);  // writing to the card can stall now; leaving must not
#endif
            line("OUT OF MEMORY while %s: leaving, to keep the machine running", stage.c_str());
            if (FILE* f = marker.empty() ? nullptr : std::fopen(marker.c_str(), "w")) {
                std::fprintf(f, "%s\n", stage.c_str());
                std::fclose(f);
            }
            std::_Exit(kOutOfMemory);  // nothing that could allocate
        }
        SDL_Delay(50);
    }
}

#ifdef __GLIBC__
// Writes where a crash happened, then lets it happen.
inline void crashed(int signal) {
    if (file) {
        const int out = fileno(file);
        char text[160];
        const int n = std::snprintf(text, sizeof text, "CRASH: signal %d while %s\n", signal, stage.c_str());
        if (n > 0 && write(out, text, size_t(n)) < 0) {}
        void* frames[40];
        backtrace_symbols_fd(frames, backtrace(frames, 40), out);
        fsync(out);
    }
    std::raise(signal);  // the handler was for once only
}
#endif

// Starts the log in a folder, keeping the last one, and the guard.
inline void open(const std::string& folder) {
    const std::string path = folder + "vxpinball.log";
    std::rename(path.c_str(), (path + ".old").c_str());
    file = std::fopen(path.c_str(), "w");
    marker = folder + "out-of-memory";
#ifdef __GLIBC__
    void* warm[1];
    backtrace(warm, 1);  // loads what it needs now, not in the middle of a crash
    struct sigaction action = {};
    action.sa_handler = crashed;
    action.sa_flags = SA_RESETHAND | SA_NODEFER;
    for (int signal : {SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL}) sigaction(signal, &action, nullptr);
#endif
    line("started; memory %ld MB, keeping %ld MB free", total(), reserve());
#ifdef __linux__
    if (SDL_Thread* thread = SDL_CreateThread(watch, "memory", nullptr)) SDL_DetachThread(thread);
#endif
}

// What the guard left the last time, once.
inline std::string lastFailure() {
    std::string what;
    if (FILE* f = marker.empty() ? nullptr : std::fopen(marker.c_str(), "r")) {
        char text[256] = "";
        if (std::fgets(text, sizeof text, f)) what.assign(text, std::strcspn(text, "\r\n"));
        std::fclose(f);
        std::remove(marker.c_str());
    }
    return what;
}
}  // namespace logfile
