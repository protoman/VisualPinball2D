// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// The picture above a machine, from a table's .directb2s file: an XML file with
// the artwork, the lamps over it and the score reels, pictures in base64.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>
#include <SDL.h>
#include "game.hpp"  // BackglassState: what the script tells the backglass

struct Backglass {
    struct Lamp {
        int romType = 0, rom = 0;  // 1 lamp, 2 solenoid, 3 general illumination
        bool inverted = false, initial = false;
        int bulb = 0;              // its own number, which animations go by
        int id = 0, value = 0;     // the script's number; lit at this value, if not 0
        int x = 0, y = 0, width = 0, height = 0;
        std::vector<uint8_t> image;
    };
    struct Reel {
        int player = 0;  // 0 shows the number of credits
        int digits = 1;
        std::string type;  // the name of the picture of its 0
        int x = 0, y = 0, width = 0, height = 0;
    };
    // A row of segment digits, lit by the script.
    struct Led {
        int first = 1, digits = 1;  // numbers run on from one row to the next
        uint8_t r = 255, g = 40, b = 0;
        int x = 0, y = 0, width = 0, height = 0;
    };
    // Lamps switched on and off in turn, when the script asks or from the start.
    struct Animation {
        struct Step {
            std::vector<int> on, off;  // bulbs
            int waitOn = 0, waitOff = 0;  // intervals to stay after each
        };
        std::string name;
        int interval = 100, loops = 1;  // ms; 0 loops: until stopped
        bool autostart = false;
        std::vector<Step> steps;
    };
    std::vector<Animation> animations;
    std::vector<uint8_t> image;
    std::vector<Lamp> lamps;
    std::vector<Reel> reels;
    std::vector<Led> leds;
    std::map<std::string, std::vector<uint8_t>> pictures;  // of reel digits
};

// Looks for the backglass of a table file: beside it, then in a backglass
// folder next to the table's folder. Empty if there is none.
std::string findBackglass(const std::string& table);
// False if the file cannot be read or has no picture.
bool loadBackglass(const std::string& path, Backglass& out);
bool backglassLit(const Backglass::Lamp& lamp, const BackglassState& state);
// The bulbs an animation holds on or off so long after it started; nothing once
// it is over.
std::map<int, bool> animationAt(const Backglass::Animation& animation, long ms);

class BackglassView {
public:
    BackglassView(SDL_Renderer* renderer, const Backglass& glass);
    ~BackglassView();
    BackglassView(const BackglassView&) = delete;
    BackglassView& operator=(const BackglassView&) = delete;
    float aspect() const { return height_ ? float(width_) / float(height_) : 0; }  // 0: no picture
    void draw(const BackglassState& state, const SDL_FRect& area);  // top aligned

private:
    // Each animation running: which start of it, and when that was seen.
    struct Running { unsigned start = 0; uint32_t since = 0; };
    std::map<std::string, Running> running_;
    SDL_Texture* load(const std::vector<uint8_t>& file, float scale);
    SDL_Renderer* renderer_;
    const Backglass& glass_;
    SDL_Texture* picture_ = nullptr;
    std::vector<SDL_Texture*> lamps_;
    std::map<std::string, SDL_Texture*> digits_;
    int width_ = 0, height_ = 0;  // of the artwork as the file places things on it
};
