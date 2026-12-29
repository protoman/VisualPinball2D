// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// What a script builds for "FlexDMD", a programmable display: either rows of
// sixteen-segment characters, or a stage of boxes, text and video clips. The
// script fills this in; dmd.cpp draws it.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct FlexActor {
    enum class Kind { Group, Frame, Label, Video };
    Kind kind = Kind::Group;
    std::string name, text, file;  // file: of a picture or clip, as the script names it
    float x = 0, y = 0, width = 0, height = 0;
    int align = 0;  // which point of the actor sits at x, y: 0 top left, by rows of three
    bool visible = true, fill = false, loop = true;
    float thickness = 0, outline = 0;
    uint32_t color = 0x00ffffff, fillColor = 0, borderColor = 0x00ffffff;  // 0x00BBGGRR
    int fontWidth = 5, fontHeight = 9;
    std::vector<const FlexActor*> children;  // drawn in this order
};

struct FlexScreen {
    bool show = true, run = false;
    int width = 128, height = 32;
    uint32_t color = 0x0000a0ff;     // of the lit segments, 0x00BBGGRR
    std::vector<uint16_t> segments;  // two rows of sixteen: bit 0 is segment a, ...
    FlexActor stage;
};
