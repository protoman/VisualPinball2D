// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
#pragma once
#include "table.hpp"

// Applies a primitive's rotation, offset and second rotation to a scaled point.
void turnModel(const Item& item, float& x, float& y, float& z);

// The height of a ramp at each point of its middle line (from spline()): a
// slope from one end to the other, plus what the control points add.
std::vector<float> rampHeights(const Item& ramp, const std::vector<Vec2>& path, const std::vector<int>& source);

// Turns control points into a polyline, curving through points marked smooth.
std::vector<Vec2> spline(const std::vector<ControlPoint>& points, bool closed, int steps = 8,
                         std::vector<int>* source = nullptr);  // control segment of each line
