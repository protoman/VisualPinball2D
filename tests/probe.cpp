// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// Loads a table and plays it for a while with no picture or sound, and reports
// what happened, how much memory it took and how long. For trying a new machine.
#include "game.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <malloc.h>
#ifdef __PPU__
#include <sys/process.h>
SYS_PROCESS_PARAM(1001, 0x100000)  // a script interpreter wants more stack than is given
#endif

static double heapMB() {
#if defined(__GLIBC__)
    const auto m = mallinfo2();
    return double(m.uordblks + m.hblkhd) / 1048576;
#else
    const auto m = mallinfo();  // newlib
    return double(m.uordblks) / 1048576;
#endif
}
static double seconds() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

int main(int argc, char** argv) {
    const char* path = argc > 1 ? argv[1] : "/app_home/table.vpx";
    const int play = argc > 2 ? std::atoi(argv[2]) : 30;  // seconds of table time
    const double start = seconds();
    static Table table;
    try {
        table = loadTable(path);
    } catch (const std::exception& e) {
        std::printf("cannot load: %s\n", e.what());
        return 1;
    }
    const double loaded = seconds();
    std::printf("table: %u items, script %u KB, heap %.1f MB, load %.1f s\n",
                unsigned(table.items.size()), unsigned(table.script.size() / 1024), heapMB(), loaded - start);
    std::fflush(stdout);
    Game game(table);
    const double built = seconds();
    std::printf("game: scripted %d, script errors %d, heap %.1f MB, start %.1f s\n",
                int(game.scripted()), game.scriptErrors(), heapMB(), built - loaded);
    std::fflush(stdout);
    // A coin, Start, the plunger, then the flippers every so often.
    for (int ms = 0; ms < play * 1000; ++ms) {
        if (ms == 1000) game.key(Key::Coin, true);
        if (ms == 1100) game.key(Key::Coin, false);
        if (ms == 2000) game.key(Key::Start, true);
        if (ms == 2100) game.key(Key::Start, false);
        if (ms % 8000 == 5000) game.key(Key::Plunger, true);
        if (ms % 8000 == 6000) game.key(Key::Plunger, false);
        if (ms % 700 == 300) game.key(Key::LeftFlipper, true), game.key(Key::RightFlipper, true);
        if (ms % 700 == 500) game.key(Key::LeftFlipper, false), game.key(Key::RightFlipper, false);
        game.step();
        if (ms % 16 == 0) game.frame(), game.takeSounds();
    }
    const double played = seconds() - built;
    std::printf("played: %d s in %.1f s (%.2f ms a 60th), errors %d, heap %.1f MB\n", play, played,
                played * 1000 / (play * 60), game.scriptErrors(), heapMB());
    for (const auto& line : game.display()) std::printf("  %s\n", line.c_str());
    std::printf("DONE\n");
    return 0;
}
