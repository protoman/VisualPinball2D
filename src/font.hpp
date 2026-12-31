// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// A 5x7 dot font for the score display. Each row holds five bits, leftmost high.
#pragma once
#include <SDL.h>
#include <cstdint>
#include <string>
#include <vector>

inline const uint8_t* glyph(char c) {
    static const uint8_t digits[10][7] = {
        {14, 17, 19, 21, 25, 17, 14}, {4, 12, 4, 4, 4, 4, 14},      {14, 17, 1, 2, 4, 8, 31},
        {31, 2, 4, 2, 1, 17, 14},     {2, 6, 10, 18, 31, 2, 2},     {31, 16, 30, 1, 1, 17, 14},
        {6, 8, 16, 30, 17, 17, 14},   {31, 1, 2, 4, 8, 8, 8},       {14, 17, 17, 14, 17, 17, 14},
        {14, 17, 17, 15, 1, 2, 12}};
    static const uint8_t letters[26][7] = {
        {14, 17, 17, 31, 17, 17, 17}, {30, 17, 17, 30, 17, 17, 30}, {14, 17, 16, 16, 16, 17, 14},
        {28, 18, 17, 17, 17, 18, 28}, {31, 16, 16, 30, 16, 16, 31}, {31, 16, 16, 30, 16, 16, 16},
        {14, 17, 16, 23, 17, 17, 15}, {17, 17, 17, 31, 17, 17, 17}, {14, 4, 4, 4, 4, 4, 14},
        {7, 2, 2, 2, 2, 18, 12},      {17, 18, 20, 24, 20, 18, 17}, {16, 16, 16, 16, 16, 16, 31},
        {17, 27, 21, 21, 17, 17, 17}, {17, 17, 25, 21, 19, 17, 17}, {14, 17, 17, 17, 17, 17, 14},
        {30, 17, 17, 30, 16, 16, 16}, {14, 17, 17, 17, 21, 18, 13}, {30, 17, 17, 30, 20, 18, 17},
        {15, 16, 16, 14, 1, 1, 30},   {31, 4, 4, 4, 4, 4, 4},       {17, 17, 17, 17, 17, 17, 14},
        {17, 17, 17, 17, 17, 10, 4},  {17, 17, 17, 21, 21, 21, 10}, {17, 17, 10, 4, 10, 17, 17},
        {17, 17, 17, 10, 4, 4, 4},    {31, 1, 2, 4, 8, 16, 31}};
    static const uint8_t blank[7] = {}, slash[7] = {0, 1, 2, 4, 8, 16, 0}, colon[7] = {0, 12, 12, 0, 12, 12, 0},
                         dash[7] = {0, 0, 0, 31, 0, 0, 0}, dot[7] = {0, 0, 0, 0, 0, 12, 12},
                         bang[7] = {4, 4, 4, 4, 4, 0, 4},
                         open[7] = {2, 4, 8, 8, 8, 4, 2}, shut[7] = {8, 4, 2, 2, 2, 4, 8},
                         under[7] = {0, 0, 0, 0, 0, 0, 31},
                         percent[7] = {24, 25, 2, 4, 8, 19, 3};
    if (c >= '0' && c <= '9') return digits[c - '0'];
    if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    if (c >= 'A' && c <= 'Z') return letters[c - 'A'];
    if (c == '/') return slash;
    if (c == ':') return colon;
    if (c == '-') return dash;
    if (c == '.' || c == ',') return dot;
    if (c == '!') return bang;
    if (c == '(' || c == '[') return open;
    if (c == ')' || c == ']') return shut;
    if (c == '_') return under;
    if (c == '%') return percent;
    return blank;
}

// Draws one line with its top left corner at (x, y) in the current draw colour.
// A character is 6 dots wide and 7 high.
inline void drawText(SDL_Renderer* renderer, const std::string& text, float x, float y, float dot) {
    std::vector<SDL_FRect> cells;  // drawn at once, which costs far less
    for (size_t i = 0; i < text.size(); ++i, x += 6 * dot) {
        const uint8_t* rows = glyph(text[i]);
        for (int row = 0; row < 7; ++row)
            for (int column = 0; column < 5; ++column)
                if (rows[row] & (16 >> column)) {
                    cells.push_back({x + float(column) * dot, y + float(row) * dot, dot, dot});
                }
    }
    if (!cells.empty()) SDL_RenderFillRectsF(renderer, cells.data(), int(cells.size()));
}
