// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// Draws what a script put on its programmable display. Lettering is our own,
// sized like the fonts the script asks for; clips are read from the GIF files
// beside the table.
#pragma once
#include <SDL.h>
#include <future>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "flex.hpp"

// One digit of a segment display, in the colour the renderer is set to: bits
// a b c d e f g1 dp h j k g2 l m n, from the lowest.
void drawSegmentDigit(SDL_Renderer* renderer, uint32_t bits, const SDL_FRect& at, float thickness);

class DmdView {
public:
    DmdView(SDL_Renderer* renderer, std::string tableFolder);
    ~DmdView();
    DmdView(const DmdView&) = delete;
    DmdView& operator=(const DmdView&) = delete;
    // Renders the screen into a texture of its own size; null if it cannot.
    SDL_Texture* draw(const FlexScreen& screen);

private:
    struct Clip {
        std::vector<SDL_Surface*> frames;
        std::vector<int> delays;  // ms
        int length = 0;
        int wide = 0, high = 0;   // as stored
        ~Clip();
    };
    struct Loading {
#ifndef __PPU__
        std::future<std::shared_ptr<Clip>> coming;  // read on another thread
#endif
        std::shared_ptr<Clip> clip;
        SDL_Texture* texture = nullptr;
        int shown = -1, seeks = 0;
        double at = 0;  // ms into it
        Uint64 since = 0, used = 0;
    };
    // Where its parent has put an actor: origin, size, scale and brightness.
    struct Place { float x, y, width, height, zoom, fade; };
    void actor(const FlexActor& a, const Place& parent);
    void clip(const FlexActor& a, const SDL_FRect& box, float zoom, float fade);
    void segments(const FlexScreen& screen);

    SDL_Renderer* renderer_;
    std::string folder_, project_;  // the table's, and the script's below it
    SDL_Texture* canvas_ = nullptr;
    int width_ = 0, height_ = 0;
    std::map<std::string, Loading> clips_;
};
