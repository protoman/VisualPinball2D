// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// The fixed artwork of a table as flat, textured triangles seen from above.
#pragma once
#include <array>
#include <SDL.h>
#include <string>
#include <vector>
#include "table.hpp"

struct Shape {
    float z = 0;                  // drawing order
    bool aboveBall = false;       // high enough for the ball to pass underneath
    int item = -1;                // set for things that can disappear (drop targets)
    int source = -1;              // item it draws, which the script may show or hide
    int flipper = -1;             // set for artwork that turns with a flipper (its shadow)
    float height = 0;             // how far above the playfield it is drawn
    std::vector<float> heights;   // per vertex, when not all at one height
    float area = 0;               // thin things are drawn over broad ones of equal height
    bool sharp = false;           // its picture holds small lettering, so keep it large
    std::string image;            // lower-case name, empty for a plain colour
    std::vector<SDL_Vertex> vertices;  // positions in table units
    std::vector<int> indices;
    mutable SDL_FRect box{0, 0, -1, -1};  // where it is drawn, once the view has measured it
    mutable std::vector<std::array<int, 3>> rim;  // its outline, once the view has found it
    mutable bool rimmed = false;
};

// Sorted bottom to top.
std::vector<Shape> buildScene(const Table& table);
// The light a flasher throws, or nothing if it is not one we draw.
std::vector<Shape> buildFlash(const Table& table, const Item& item, int index);
// The shapes of one model, which may stand elsewhere than the table has it.
std::vector<Shape> buildModel(const Table& table, const Item& item, int index);
