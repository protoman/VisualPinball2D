// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// The picture as the player sees it. On a monitor mounted on its side, which the
// system does not know about, everything is drawn to a canvas of the player's
// shape and turned on to the screen at the end.
#pragma once
#include <SDL.h>

namespace screen {

inline int turned = 0;  // degrees clockwise: 0, 90 or 270
inline SDL_Texture* kept = nullptr;

// Where drawing goes when it has not been sent to a texture of its own.
inline SDL_Texture* canvas() { return turned ? kept : nullptr; }

// The size to lay things out in, whatever is being drawn to just now.
inline void size(SDL_Renderer* renderer, int* width, int* height) {
    SDL_Texture* const target = SDL_GetRenderTarget(renderer);
    if (target) SDL_SetRenderTarget(renderer, nullptr);
    SDL_GetRendererOutputSize(renderer, turned ? height : width, turned ? width : height);
    if (target) SDL_SetRenderTarget(renderer, target);
}

// Before drawing a frame.
inline void begin(SDL_Renderer* renderer) {
    if (!turned) {
        if (kept) SDL_DestroyTexture(kept);
        kept = nullptr;
    } else {
        int w = 0, h = 0, have = 0, high = 0;
        size(renderer, &w, &h);
        if (kept) SDL_QueryTexture(kept, nullptr, nullptr, &have, &high);
        if (have != w || high != h) {
            if (kept) SDL_DestroyTexture(kept);
            kept = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
        }
    }
    SDL_SetRenderTarget(renderer, canvas());
}

// After drawing it, before SDL_RenderPresent.
inline void end(SDL_Renderer* renderer) {
    if (!canvas()) return;
    SDL_SetRenderTarget(renderer, nullptr);
    int w = 0, h = 0, across = 0, down = 0;
    SDL_GetRendererOutputSize(renderer, &w, &h);
    SDL_QueryTexture(kept, nullptr, nullptr, &across, &down);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    const SDL_Rect to{(w - across) / 2, (h - down) / 2, across, down};
    SDL_RenderCopyEx(renderer, kept, nullptr, &to, turned, nullptr, SDL_FLIP_NONE);
}

}  // namespace screen
