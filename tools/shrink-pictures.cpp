// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// Writes smaller copies of a table's large pictures into the folder beside it,
// for a machine with too little memory to unpack them, such as a PlayStation 3.
// The table itself is not changed.
//   shrink-pictures table.vpx [largest side, 2048]
#include <SDL.h>
#include <SDL_image.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include "table.hpp"

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s table.vpx [largest side]\n", argv[0]);
        return 2;
    }
    const int most = argc > 2 ? std::atoi(argv[2]) : 2048;
    if (most < 16) return 2;
    Table table;
    try {
        table = loadTable(argv[1]);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
    auto pictures = table.images;
    if (!table.playfield.empty()) pictures.emplace(table.playfieldImage, table.playfield);
    int written = 0, failed = 0;
    for (const auto& [name, asset] : pictures) {
        if (std::max(asset.width(), asset.height()) <= most) continue;
        const std::vector<uint8_t> file = asset.bytes();
        SDL_Surface* raw = IMG_Load_RW(SDL_RWFromConstMem(file.data(), int(file.size())), 1);
        SDL_Surface* whole = raw ? SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_ARGB8888, 0) : nullptr;
        SDL_FreeSurface(raw);
        if (!whole) continue;  // not a picture the game reads either
        const float k = float(most) / std::max(whole->w, whole->h);
        SDL_Surface* small = SDL_CreateRGBSurfaceWithFormat(0, std::max(1, int(whole->w * k)),
                                                            std::max(1, int(whole->h * k)), 32,
                                                            SDL_PIXELFORMAT_ARGB8888);
        const std::string to = smallerPicture(argv[1], name);
        std::error_code error;
        std::filesystem::create_directories(std::filesystem::path(to).parent_path(), error);
        bool done = false;
        if (small) {
            SDL_SetSurfaceBlendMode(whole, SDL_BLENDMODE_NONE);
            done = SDL_SoftStretchLinear(whole, nullptr, small, nullptr) == 0 && IMG_SavePNG(small, to.c_str()) == 0;
        }
        if (done) std::printf("%s: %dx%d to %dx%d\n", name.c_str(), whole->w, whole->h, small->w, small->h), ++written;
        else std::fprintf(stderr, "cannot write %s: %s\n", to.c_str(), SDL_GetError()), ++failed;
        SDL_FreeSurface(small);
        SDL_FreeSurface(whole);
    }
    std::printf("%d pictures written\n", written);
    return failed ? 1 : 0;
}
