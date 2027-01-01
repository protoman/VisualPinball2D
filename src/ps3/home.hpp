// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// Where things are on the PS3: beside the program. Tables go in tables/, what is
// saved in data/. The console passes no arguments, so args.txt there may give
// some, one to a line.
#pragma once
#include <SDL.h>
#include <cstdlib>
#include <fstream>
#include <string>
#include <sys/process.h>
#include <sys/stat.h>
#include <vector>

// The table scripts' interpreter wants more stack than is given.
SYS_PROCESS_PARAM(1001, 0x100000)

namespace ps3 {
inline std::string home = "/app_home/";  // set from the program's own path

inline std::vector<std::string> arguments(int argc, char** argv) {
    const std::string own = argc > 0 && argv[0] ? argv[0] : "";
    if (own.find('/') != std::string::npos) home = own.substr(0, own.rfind('/') + 1);
    // The helper scripts cannot be found from the program's path there.
    setenv("VXPINBALL_SCRIPTS", (home + "scripts").c_str(), 1);
    std::vector<std::string> all{own};
    std::ifstream in(home + "args.txt");
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) all.push_back(line);
    }
    return all;
}

// Where tables are looked for: a USB stick's, if it has the folder, or else
// beside the program.
inline std::string tables() {
    struct stat found;
    const char* stick = "/dev_usb000/vxpinball/tables";
    if (stat(stick, &found) == 0 && S_ISDIR(found.st_mode)) return stick;
    return home + "tables";
}

// As SDL_GetPrefPath gives it: to be freed with SDL_free.
inline char* prefPath(const char*, const char*) {
    const std::string folder = home + "data/";
    mkdir(folder.c_str(), 0777);
    return SDL_strdup(folder.c_str());
}
// As SDL_GetBasePath gives it, which is where roms/ is looked for: on the USB
// stick if it has that folder.
inline char* basePath() {
    struct stat found;
    const bool stick = stat("/dev_usb000/vxpinball/roms", &found) == 0 && S_ISDIR(found.st_mode);
    return SDL_strdup(stick ? "/dev_usb000/vxpinball/" : home.c_str());
}
}  // namespace ps3

#define SDL_GetBasePath ps3::basePath
#define SDL_GetPrefPath ps3::prefPath
