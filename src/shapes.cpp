// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// Centripetal Catmull-Rom. Unlike the uniform form it does not overshoot where
// control points are unevenly spaced, and it is the curve table authors see in
// Visual Pinball, so edges they lined up stay lined up.
#include "shapes.hpp"
#include <algorithm>
#include <cmath>

std::vector<Vec2> spline(const std::vector<ControlPoint>& p, bool closed, int steps,
                         std::vector<int>* source) {
    std::vector<Vec2> out;
    const int n = int(p.size());
    if (n < 2) return out;
    auto at = [&](int i) -> const ControlPoint& {
        if (closed) return p[size_t((i % n + n) % n)];
        return p[size_t(i < 0 ? 0 : i >= n ? n - 1 : i)];
    };
    const int segments = closed ? n : n - 1;
    for (int s = 0; s < segments; ++s) {
        const auto& a = at(s);
        const auto& b = at(s + 1);
        // A sharp end point stands in for its own missing neighbour.
        const Vec2 p0 = a.smooth ? at(s - 1).pos : a.pos, p1 = a.pos;
        const Vec2 p2 = b.pos, p3 = b.smooth ? at(s + 2).pos : b.pos;

        // Knot spacing is the square root of the distance between points.
        auto knot = [](Vec2 u, Vec2 v) { return std::sqrt(std::hypot(v.x - u.x, v.y - u.y)); };
        float d1 = knot(p1, p2), d0 = knot(p0, p1), d2 = knot(p2, p3);
        if (d1 < 1e-4f) d1 = 1;
        if (d0 < 1e-4f) d0 = d1;
        if (d2 < 1e-4f) d2 = d1;

        // Longer curves get more segments so that they stay round.
        const float chord = std::hypot(p2.x - p1.x, p2.y - p1.y);
        const int count = (a.smooth || b.smooth) ? std::clamp(int(chord / 15), steps, 40) : 1;

        auto axis = [&](float v0, float v1, float v2, float v3, float t) {
            const float m1 = ((v1 - v0) / d0 - (v2 - v0) / (d0 + d1) + (v2 - v1) / d1) * d1;
            const float m2 = ((v2 - v1) / d1 - (v3 - v1) / (d1 + d2) + (v3 - v2) / d2) * d1;
            const float c2 = 3 * (v2 - v1) - 2 * m1 - m2, c3 = 2 * (v1 - v2) + m1 + m2;
            return v1 + t * (m1 + t * (c2 + t * c3));
        };
        for (int i = 0; i < count; ++i) {
            const float t = float(i) / float(count);
            if (source) source->push_back(s);
            out.push_back({axis(p0.x, p1.x, p2.x, p3.x, t), axis(p0.y, p1.y, p2.y, p3.y, t)});
        }
    }
    out.push_back(closed ? out.front() : p.back().pos);
    return out;
}

std::vector<float> rampHeights(const Item& it, const std::vector<Vec2>& path, const std::vector<int>& source) {
    std::vector<float> along{0};
    for (size_t i = 1; i < path.size(); ++i)
        along.push_back(along.back() + std::hypot(path[i].x - path[i - 1].x, path[i].y - path[i - 1].y));
    const float total = std::max(along.back(), 1e-3f);
    std::vector<float> heights(path.size(), it.heightBottom);
    size_t first = 0;  // of the control segment being walked
    for (size_t i = 0; i < path.size(); ++i) {
        heights[i] += (it.heightTop - it.heightBottom) * along[i] / total;
        if (source.empty()) continue;
        const int s = source[std::min(i, source.size() - 1)];
        if (s != source[first]) first = i;
        size_t next = first;
        while (next < source.size() && source[next] == s) ++next;
        const float length = along[std::min(next, path.size() - 1)] - along[first];
        const float t = length > 0 ? std::clamp((along[i] - along[first]) / length, 0.f, 1.f) : 0;
        const float a = it.points[size_t(s)].z, b = it.points[std::min(size_t(s) + 1, it.points.size() - 1)].z;
        heights[i] += a + (b - a) * t;
    }
    return heights;
}

void turnModel(const Item& it, float& x, float& y, float& z) {
    // RotX, RotY, RotZ, TransX, TransY, TransZ, ObjRotX, ObjRotY, ObjRotZ
    const float* r = it.rotTra;
    auto rotate = [](float& u, float& v, float degrees) {
        const float radians = degrees * 3.14159265f / 180.f;
        const float c = std::cos(radians), s = std::sin(radians);
        const float a = u * c - v * s, b = u * s + v * c;
        u = a;
        v = b;
    };
    rotate(x, y, r[2]);
    rotate(z, x, r[1]);
    rotate(y, z, r[0]);
    rotate(x, y, r[8]);
    rotate(z, x, r[7]);
    rotate(y, z, r[6]);
}
