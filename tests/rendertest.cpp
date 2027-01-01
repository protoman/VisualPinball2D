// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// Draws one scene using every kind of drawing we do and saves its pixels, so
// that the PS3's drawing can be set beside SDL's own: tools/compare-render.py.
#define SDL_MAIN_HANDLED
#ifdef __PPU__
#include "ps3/render.h"
#else
#include <SDL.h>
#endif
#include <cstdio>
#include <vector>

namespace {
constexpr int kW = 640, kH = 360;

SDL_Texture* checks(SDL_Renderer* r, int w = 64, int h = 64) {
    SDL_Texture* t = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
    std::vector<Uint32> p(size_t(w) * size_t(h));
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)  // four colours in quarters, fading downwards, in squares
            p[size_t(y * w + x)] = Uint32(255 - y * 3 * 64 / h) << 24 | ((x * 8 / w + y * 8 / h) % 2 ? 0x404040u : 0u) |
                                   (x < w / 2 ? (y < h / 2 ? 0xff0000u : 0x0000ffu) : (y < h / 2 ? 0x00ff00u : 0xffff00u));
    SDL_UpdateTexture(t, nullptr, p.data(), w * 4);
    SDL_SetTextureScaleMode(t, SDL_ScaleModeNearest);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    return t;
}

void fill(SDL_Renderer* r, float x, float y, float w, float h, Uint8 red, Uint8 g, Uint8 b, Uint8 a,
          SDL_BlendMode mode) {
    SDL_SetRenderDrawBlendMode(r, mode);
    SDL_SetRenderDrawColor(r, red, g, b, a);
    const SDL_FRect f{x, y, w, h};
    SDL_RenderFillRectF(r, &f);
}

void scene(SDL_Renderer* r, SDL_Texture* picture, SDL_Texture* aside) {
    SDL_SetRenderDrawColor(r, 40, 60, 80, 255);
    SDL_RenderClear(r);
    // Rectangles: solid, see-through, adding light, and multiplying.
    fill(r, 10, 10, 60, 40, 200, 30, 30, 255, SDL_BLENDMODE_NONE);
    fill(r, 40, 30, 60, 40, 30, 200, 30, 128, SDL_BLENDMODE_BLEND);
    fill(r, 90, 10, 60, 40, 100, 100, 100, 200, SDL_BLENDMODE_ADD);
    fill(r, 130, 30, 60, 40, 200, 100, 50, 255, SDL_BLENDMODE_MOD);
    // A triangle shaded between its corners, and a textured one by index.
    const SDL_Vertex plain[3] = {{{200, 10}, {255, 0, 0, 255}, {0, 0}},
                                 {{300, 90}, {0, 255, 0, 255}, {0, 0}},
                                 {{200, 90}, {0, 0, 255, 128}, {0, 0}}};
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(r, nullptr, plain, 3, nullptr, 0);
    const SDL_Vertex square[4] = {{{310, 10}, {255, 255, 255, 255}, {0, 0}},
                                  {{438, 20}, {255, 255, 255, 255}, {1, 0}},
                                  {{428, 140}, {255, 128, 255, 255}, {1, 1}},
                                  {{300, 130}, {255, 255, 255, 255}, {0, 1}}};
    const int order[6] = {0, 1, 2, 0, 2, 3};
    SDL_RenderGeometry(r, picture, square, 4, order, 6);
    // A part of a picture, enlarged; then faded and tinted.
    const SDL_Rect part{16, 16, 32, 32};
    SDL_FRect to{450, 10, 96, 96};
    SDL_RenderCopyF(r, picture, &part, &to);
    SDL_SetTextureAlphaMod(picture, 128);
    SDL_SetTextureColorMod(picture, 255, 128, 64);
    to = {540, 60, 64, 64};
    SDL_RenderCopyF(r, picture, nullptr, &to);
    SDL_SetTextureAlphaMod(picture, 255);
    SDL_SetTextureColorMod(picture, 255, 255, 255);
    const SDL_Rect turned{40, 100, 80, 80};
    SDL_RenderCopyEx(r, picture, nullptr, &turned, 30, nullptr, SDL_FLIP_NONE);
    // Drawn aside first, onto nothing, then laid over: as our cached layers are.
    SDL_SetRenderTarget(r, aside);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 0);
    SDL_RenderClear(r);
    to = {10, 10, 100, 100};
    SDL_RenderCopyF(r, picture, nullptr, &to);
    fill(r, 60, 60, 90, 60, 0, 80, 80, 128, SDL_BLENDMODE_BLEND);
}
}  // namespace

int main(int argc, char** argv) {
    const char* out = argc > 1 ? argv[1] : "/app_home/shot.raw";
#ifdef __PPU__
    SDL_Renderer* r = ps3CreateRenderer();
#else
    if (SDL_Init(SDL_INIT_VIDEO)) return 1;
    SDL_Window* w = SDL_CreateWindow("", 0, 0, kW, kH, SDL_WINDOW_HIDDEN);
    SDL_Renderer* r = SDL_CreateRenderer(w, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_TARGETTEXTURE);
#endif
    if (!r) {
        std::printf("no renderer: %s\nDONE\n", SDL_GetError());
        return 1;
    }
    SDL_Texture* picture = checks(r);
    // Sizes whose rows do not fill the chip's 64 byte steps, as a table's do.
    SDL_Texture* odd = checks(r, 100, 100);
    SDL_Texture* large = checks(r, 616, 1280);
    // The last one made before the surfaces drawn on, which lie next to it.
    SDL_Texture* late = checks(r, 100, 100);
    SDL_Texture* frame = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, kW, kH);
    SDL_Texture* aside = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, 200, 150);
    const SDL_BlendMode premultiplied = SDL_ComposeCustomBlendMode(
        SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD, SDL_BLENDFACTOR_ONE,
        SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
    std::vector<Uint32> pixels(kW * kH);
    // A few frames, so that the screen's buffers are gone round.
    for (int i = 0; i < 4; ++i) {
        SDL_SetRenderTarget(r, frame);
        scene(r, picture, aside);
        // The scene ends drawing aside: lay that over the frame.
        SDL_SetRenderTarget(r, frame);
        SDL_SetTextureBlendMode(aside, premultiplied);
        SDL_FRect to{150, 180, 200, 150};
        SDL_RenderCopyF(r, aside, nullptr, &to);
        // Clipped, outlined, and a handful of little squares.
        const SDL_Rect clip{380, 180, 100, 80};
        SDL_RenderSetClipRect(r, &clip);
        fill(r, 360, 160, 200, 200, 255, 255, 255, 96, SDL_BLENDMODE_BLEND);
        SDL_RenderSetClipRect(r, nullptr);
        SDL_SetRenderDrawColor(r, 255, 255, 0, 255);
        const SDL_FRect ring{500, 180, 100, 80};
        SDL_RenderDrawRectF(r, &ring);
        std::vector<SDL_FRect> dots;
        for (int k = 0; k < 40; ++k) dots.push_back({float(390 + k % 10 * 20), float(290 + k / 10 * 15), 8, 8});
        SDL_RenderFillRectsF(r, dots.data(), int(dots.size()));
        const SDL_FRect beside{20, 200, 60, 60}, below{20, 270, 40, 83};
        SDL_RenderCopyF(r, odd, nullptr, &beside);
        SDL_RenderCopyF(r, large, nullptr, &below);
        const SDL_FRect after{90, 200, 60, 60};
        SDL_RenderCopyF(r, late, nullptr, &after);
        SDL_RenderReadPixels(r, nullptr, SDL_PIXELFORMAT_ARGB8888, pixels.data(), kW * 4);
        SDL_SetRenderTarget(r, nullptr);
        SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
        SDL_RenderClear(r);
        const SDL_FRect shown{0, 0, kW, kH};
        SDL_SetTextureBlendMode(frame, SDL_BLENDMODE_NONE);
        SDL_RenderCopyF(r, frame, nullptr, &shown);
        SDL_RenderPresent(r);
    }
    std::FILE* f = std::fopen(out, "wb");
    if (!f) {
        std::printf("cannot write %s\nDONE\n", out);
        return 1;
    }
    for (const Uint32 p : pixels) {  // as red, green, blue whatever the byte order
        const unsigned char rgb[3] = {static_cast<unsigned char>(p >> 16), static_cast<unsigned char>(p >> 8),
                                      static_cast<unsigned char>(p)};
        std::fwrite(rgb, 1, 3, f);
    }
    std::fclose(f);
    std::printf("drawn and saved\nDONE\n");
    return 0;
}
