// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
#include "scene.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include "physics.hpp"
#include "shapes.hpp"

namespace {
constexpr float kDegrees = 3.14159265f / 180.f;
constexpr float kBallTop = 2 * Physics::kBallRadius;

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
Vec2 polar(Vec2 c, float degrees, float r) {
    return {c.x + std::sin(degrees * kDegrees) * r, c.y - std::cos(degrees * kDegrees) * r};
}
float clamp01(float v) { return std::clamp(v, 0.f, 1.f); }

SDL_Color shade(uint32_t bgr, float light, float opacity) {
    auto channel = [&](int shift) { return Uint8(std::min(255.f, float((bgr >> shift) & 255) * light)); };
    return {channel(0), channel(8), channel(16), Uint8(255 * clamp01(opacity))};
}

// What a material's colour does to a picture on it. A real colour dyes it: one
// picture of shading serves red rubbers and yellow ones alike. A grey only says
// how strongly the part is lit, which we settle ourselves.
uint32_t tint(uint32_t bgr) {
    int high = 0, low = 255;
    for (int shift = 0; shift < 24; shift += 8) {
        const int c = int(bgr >> shift) & 255;
        high = std::max(high, c);
        low = std::min(low, c);
    }
    if (high == 0 || (high - low) * 2 < high) return 0x00ffffff;
    // Dark ones are made for a brighter light than ours.
    const SDL_Color lifted = shade(bgr, std::max(1.f, 180.f / high), 1);
    return uint32_t(lifted.r) | uint32_t(lifted.g) << 8 | uint32_t(lifted.b) << 16;
}

constexpr float kRailWidth = 16;  // walls thinner than this are metal rails
constexpr float kSnap = 30;       // how far a plastic's edge may be pulled onto a rail

std::vector<Vec2> wallOutline(const Item& it) {
    std::vector<Vec2> outline = spline(it.points, true, 6);
    if (!outline.empty()) outline.pop_back();  // the spline repeats its first point
    return outline;
}

float meanWidth(const std::vector<Vec2>& outline) {  // twice area over perimeter
    float area = 0, around = 0;
    for (size_t i = 0; i < outline.size(); ++i) {
        const Vec2 a = outline[i], b = outline[(i + 1) % outline.size()];
        area += a.x * b.y - b.x * a.y;
        around += std::hypot(b.x - a.x, b.y - a.y);
    }
    return around > 0 ? std::fabs(area) / around : 0;
}

bool isRail(const Item& it, const std::vector<Vec2>& outline) {
    if (it.type != ItemType::Wall || !it.visible || it.droppable || it.heightBottom >= kBallTop) return false;
    return !outline.empty() && meanWidth(outline) < kRailWidth;
}

struct Builder {
    const Table& table;
    std::vector<Shape> shapes;
    std::vector<std::vector<Vec2>> rails;

    // Table authors draw raised plastics only roughly along the rails beneath
    // them, which a tilted view hides. Seen from straight above the playfield
    // peeks out, so pull nearby edges onto the rail.
    std::vector<Vec2> alignToRails(const std::vector<Vec2>& outline) const {
        std::vector<Vec2> out;
        for (size_t i = 0; i < outline.size(); ++i) {
            const Vec2 a = outline[i], b = outline[(i + 1) % outline.size()];
            const int parts = std::max(1, int(std::hypot(b.x - a.x, b.y - a.y) / 10));
            for (int k = 0; k < parts; ++k) {
                const Vec2 p{a.x + (b.x - a.x) * float(k) / float(parts), a.y + (b.y - a.y) * float(k) / float(parts)};
                Vec2 best = p;
                // Edges that lie on the cabinet walls stay where they are.
                const bool onBorder = p.x < table.left + 8 || p.x > table.right - 8 || p.y < table.top + 8;
                float nearest = onBorder ? 0 : kSnap;
                for (const auto& rail : rails)
                    for (size_t j = 0; j < rail.size(); ++j) {
                        const Vec2 u = rail[j], v = rail[(j + 1) % rail.size()];
                        const float dx = v.x - u.x, dy = v.y - u.y, len2 = dx * dx + dy * dy;
                        const float t = len2 > 0 ? clamp01(((p.x - u.x) * dx + (p.y - u.y) * dy) / len2) : 0;
                        const Vec2 q{u.x + dx * t, u.y + dy * t};
                        const float d = std::hypot(p.x - q.x, p.y - q.y);
                        if (d < nearest) nearest = d, best = q;
                    }
                out.push_back(best);
            }
        }
        return out;
    }

    Material material(const std::string& name, uint32_t fallback) const {
        auto it = table.materials.find(name);
        return it == table.materials.end() ? Material{fallback, 1} : it->second;
    }
    // The image's name if we can draw it.
    std::string usable(const std::string& image) const {
        const std::string key = lower(image);
        return table.images.count(key) ? key : std::string();
    }
    SDL_FPoint overTable(Vec2 p) const {  // texture position for images laid over the whole table
        return {clamp01((p.x - table.left) / std::max(1.f, table.right - table.left)),
                clamp01((p.y - table.top) / std::max(1.f, table.bottom - table.top))};
    }

    static void vertex(Shape& s, Vec2 p, SDL_Color c, SDL_FPoint uv = {0, 0}) {
        s.indices.push_back(int(s.vertices.size()));
        s.vertices.push_back({{p.x, p.y}, c, uv});
    }
    static void triangle(Shape& s, Vec2 a, Vec2 b, Vec2 c, SDL_Color color) {
        vertex(s, a, color);
        vertex(s, b, color);
        vertex(s, c, color);
    }
    static void disc(Shape& s, Vec2 c, float r, SDL_Color color) {
        const int sides = r > 15 ? 20 : 10;
        for (int i = 0; i < sides; ++i)
            triangle(s, c, polar(c, i * 360.f / sides, r), polar(c, (i + 1) * 360.f / sides, r), color);
    }
    static void line(Shape& s, Vec2 a, Vec2 b, float width, SDL_Color color) {
        const float dx = b.x - a.x, dy = b.y - a.y, len = std::hypot(dx, dy);
        if (len <= 0) return;
        const Vec2 n{-dy / len * width / 2, dx / len * width / 2};
        const Vec2 a1{a.x + n.x, a.y + n.y}, a2{a.x - n.x, a.y - n.y};
        const Vec2 b1{b.x + n.x, b.y + n.y}, b2{b.x - n.x, b.y - n.y};
        triangle(s, a1, b1, b2, color);
        triangle(s, a1, b2, a2, color);
    }
    static void path(Shape& s, const std::vector<Vec2>& p, float width, SDL_Color color) {
        for (size_t i = 0; i + 1 < p.size(); ++i) {
            line(s, p[i], p[i + 1], width, color);
            disc(s, p[i], width / 2, color);
        }
    }

    // Fills a polygon as horizontal slices between its corners (even-odd rule),
    // which also works when edges cross.
    static void fill(Shape& s, const std::vector<Vec2>& p, const std::function<SDL_Vertex(Vec2)>& make) {
        std::vector<float> levels;
        for (const Vec2& v : p) levels.push_back(v.y);
        std::sort(levels.begin(), levels.end());
        levels.erase(std::unique(levels.begin(), levels.end()), levels.end());
        struct Span { float top, middle, bottom; };
        auto add = [&](Vec2 v) {
            s.indices.push_back(int(s.vertices.size()));
            s.vertices.push_back(make(v));
        };
        for (size_t band = 0; band + 1 < levels.size(); ++band) {
            const float y0 = levels[band], y1 = levels[band + 1], mid = (y0 + y1) / 2;
            std::vector<Span> spans;
            for (size_t i = 0; i < p.size(); ++i) {
                const Vec2 a = p[i], b = p[(i + 1) % p.size()];
                if ((a.y < mid) == (b.y < mid)) continue;
                auto at = [&](float y) { return a.x + (b.x - a.x) * (y - a.y) / (b.y - a.y); };
                spans.push_back({at(y0), at(mid), at(y1)});
            }
            std::sort(spans.begin(), spans.end(), [](const Span& a, const Span& b) { return a.middle < b.middle; });
            for (size_t i = 0; i + 1 < spans.size(); i += 2) {
                const Span &l = spans[i], &r = spans[i + 1];
                add({l.top, y0});
                add({r.top, y0});
                add({r.bottom, y1});
                add({l.top, y0});
                add({r.bottom, y1});
                add({l.bottom, y1});
            }
        }
    }

    Shape start(float z, float zBottom) {
        Shape s;
        s.z = z;
        s.height = std::clamp(z, 0.f, 150.f);
        s.aboveBall = zBottom >= kBallTop;
        return s;
    }
    void add(Shape&& s) {
        if (s.indices.empty()) return;
        for (size_t i = 0; i + 2 < s.indices.size(); i += 3) {
            const SDL_FPoint a = s.vertices[size_t(s.indices[i])].position;
            const SDL_FPoint b = s.vertices[size_t(s.indices[i + 1])].position;
            const SDL_FPoint c = s.vertices[size_t(s.indices[i + 2])].position;
            s.area += std::fabs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x)) / 2;
        }
        shapes.push_back(std::move(s));
    }

    // Darkens whatever lies beyond the outer rails, so that no playfield shows
    // past the edge of the table.
    void offTable() {
        const float width = table.right - table.left, margin = width * 0.06f;
        const std::vector<Vec2>* arch = nullptr;  // a rail spanning the back of the table
        float archTop = table.bottom;
        for (const auto& rail : rails) {
            float x0 = table.right, x1 = table.left, y0 = table.bottom;
            for (const Vec2& p : rail) x0 = std::min(x0, p.x), x1 = std::max(x1, p.x), y0 = std::min(y0, p.y);
            if (x1 - x0 > 0.7f * width && y0 < table.top + 0.1f * width && y0 < archTop) arch = &rail, archTop = y0;
        }
        auto crossings = [](const std::vector<Vec2>& p, float y) {
            std::pair<float, float> range{1e9f, -1e9f};
            for (size_t i = 0; i < p.size(); ++i) {
                const Vec2 a = p[i], b = p[(i + 1) % p.size()];
                if ((a.y < y) == (b.y < y)) continue;
                const float x = a.x + (b.x - a.x) * (y - a.y) / (b.y - a.y);
                range = {std::min(range.first, x), std::max(range.second, x)};
            }
            return range;
        };
        Shape s;
        s.z = -1;
        const SDL_Color dark{55, 50, 46, 255};
        auto strip = [&](float x0, float x1, float y0, float y1) {
            if (x1 <= x0) return;
            triangle(s, {x0, y0}, {x1, y0}, {x1, y1}, dark);
            triangle(s, {x0, y0}, {x1, y1}, {x0, y1}, dark);
        };
        constexpr float kStep = 4;
        for (float y = table.top; y < table.bottom; y += kStep) {
            const float mid = y + kStep / 2, end = std::min(y + kStep, table.bottom);
            if (arch && mid < archTop) {
                strip(table.left, table.right, y, end);
                continue;
            }
            float left = table.left, right = table.right;
            if (arch) {
                const auto r = crossings(*arch, mid);
                // Below the apex both arms must be there: one may end before the other.
                const bool both = r.second - r.first > 0.5f * width;
                if (r.first <= r.second && (both || mid < archTop + 0.2f * width)) left = r.first, right = r.second;
            }
            // Other rails only count when they hug a side of the cabinet.
            for (const auto& rail : rails) {
                const auto r = crossings(rail, mid);
                if (r.first > r.second) continue;
                if (r.first < table.left + margin) left = std::max(left, r.first);
                if (r.second > table.right - margin) right = std::min(right, r.second);
            }
            strip(table.left, left, y, end);
            strip(right, table.right, y, end);
        }
        add(std::move(s));
    }

    void sides(const std::vector<Vec2>& outline, float bottom, float top, SDL_Color color, const Shape& owner) {
        if (top - bottom < 8 || bottom < 0) return;
        float turn = 0;  // which way round the outline goes
        for (size_t i = 0; i < outline.size(); ++i) {
            const Vec2 a = outline[i], b = outline[(i + 1) % outline.size()];
            turn += a.x * b.y - b.x * a.y;
        }
        Shape s = start(top, bottom);
        s.z -= 0.5f;  // just under its own top
        s.item = owner.item;
        for (size_t i = 0; i < outline.size(); ++i) {
            Vec2 a = outline[i], b = outline[(i + 1) % outline.size()];
            if (turn < 0) std::swap(a, b);
            if (b.x - a.x >= 0) continue;  // faces away
            const std::pair<Vec2, float> corner[6] = {{a, top}, {b, top}, {b, bottom}, {a, top}, {b, bottom}, {a, bottom}};
            for (const auto& [p, h] : corner) {
                vertex(s, p, color);
                s.heights.push_back(h);
            }
        }
        add(std::move(s));
    }

    void wall(const Item& it, int index) {
        std::vector<Vec2> outline = wallOutline(it);
        if (outline.size() < 3) return;
        const bool rail = isRail(it, outline);
        const Material m = material(it.material, 0x00909090);
        Shape s = start(it.heightTop, it.heightBottom);
        s.image = usable(it.image);
        if (it.droppable) s.item = index;
        if (s.aboveBall && meanWidth(outline) > 40) {  // narrow strips would collapse
            outline = alignToRails(outline);
        } else if (!s.aboveBall && rail && it.heightTop >= kBallTop) {
            // Drawn over the plastics; the ball cannot overlap a rail anyway.
            s.aboveBall = true;
            s.z = std::max(s.z, 59.f);
        }
        // Plastics over the playfield stay a little see-through so the ball is not lost.
        const float opacity = s.aboveBall ? std::min(m.opacity, 0.85f) : m.opacity;
        const SDL_Color color = s.image.empty() ? shade(m.color, 1, opacity)
                                                : SDL_Color{255, 255, 255, Uint8(255 * clamp01(opacity))};
        if (!rail) sides(outline, it.heightBottom, std::min(it.heightTop, 150.f), shade(m.color, 0.5f, opacity),
                         s);
        fill(s, outline, [&](Vec2 p) {
            return SDL_Vertex{{p.x, p.y}, color, s.image.empty() ? SDL_FPoint{0, 0} : overTable(p)};
        });
        add(std::move(s));
    }

    void rubber(const Item& it) {
        const Material m = material(it.material, 0x00e0e0e0);
        const auto centre = spline(it.points, true, 6);
        const float width = std::max(4.f, it.widthEnd);
        Shape s = start(it.heightTop, it.heightBottom);
        path(s, centre, width, shade(m.color, 0.65f, 1));
        path(s, centre, width * 0.5f, shade(m.color, 1, 1));
        add(std::move(s));
    }

    void ramp(const Item& it) {
        std::vector<int> segment;
        const auto mid = spline(it.points, false, 8, &segment);
        if (mid.size() < 2) return;
        const auto heights = rampHeights(it, mid, segment);
        const Material m = material(it.material, 0x00c0c0c0);
        std::vector<Vec2> a, b;
        std::vector<float> along{0};
        for (size_t i = 0; i < mid.size(); ++i) {
            const Vec2 prev = mid[i ? i - 1 : 0], next = mid[std::min(i + 1, mid.size() - 1)];
            const float dx = next.x - prev.x, dy = next.y - prev.y;
            const float len = std::max(std::hypot(dx, dy), 1e-3f);
            const float fraction = float(i) / float(mid.size() - 1);
            const float half = it.shape ? it.wireSpan / 2 : (it.width + (it.widthEnd - it.width) * fraction) / 2;
            a.push_back({mid[i].x - dy / len * half, mid[i].y + dx / len * half});
            b.push_back({mid[i].x + dy / len * half, mid[i].y - dx / len * half});
            if (i) along.push_back(along.back() + std::hypot(mid[i].x - prev.x, mid[i].y - prev.y));
        }
        // Ramp heights are stored as bottom and top of the two ends.
        const float low = std::min(it.heightBottom, it.heightTop), high = std::max(it.heightBottom, it.heightTop);
        Shape s = start(high, low);
        if (it.shape == 0) {
            s.image = usable(it.image);
            const float opacity = std::min(m.opacity, s.aboveBall ? 0.45f : 0.8f);
            const SDL_Color color = s.image.empty() ? shade(m.color, 1, opacity)
                                                    : SDL_Color{255, 255, 255, Uint8(255 * clamp01(std::max(opacity, 0.8f)))};
            for (size_t i = 0; i < mid.size(); ++i) {
                const float t = along[i] / std::max(1.f, along.back());
                s.vertices.push_back({{a[i].x, a[i].y}, color, it.wrapImage ? SDL_FPoint{0, t} : overTable(a[i])});
                s.vertices.push_back({{b[i].x, b[i].y}, color, it.wrapImage ? SDL_FPoint{1, t} : overTable(b[i])});
                if (i) {
                    const int k = int(i) * 2;
                    s.indices.insert(s.indices.end(), {k - 2, k - 1, k + 1, k - 2, k + 1, k});
                }
            }
        }
        if (it.shape == 0 && !it.image.empty()) {  // a picture panel, not a track
            add(std::move(s));
            return;
        }
        // Bare metal mostly reflects its dark surroundings.
        const SDL_Color edge = shade(m.color, it.shape == 0 ? 0.8f : 0.6f, 0.9f);
        Shape rails = start(high + 1, low);
        if (it.shape == 5) {  // one wire along the middle
            path(rails, mid, std::max(4.f, it.radius), edge);
            add(std::move(rails));
            return;
        }
        path(rails, a, it.shape == 0 ? 4 : 6, edge);
        path(rails, b, it.shape == 0 ? 4 : 6, edge);
        // Each point is as high as the nearest point of the ramp's middle line.
        for (const SDL_Vertex& v : s.vertices) {
            size_t near = 0;
            float best = 1e18f;
            for (size_t i = 0; i < mid.size(); ++i) {
                const float dx = v.position.x - mid[i].x, dy = v.position.y - mid[i].y;
                if (dx * dx + dy * dy < best) best = dx * dx + dy * dy, near = i;
            }
            s.heights.push_back(std::clamp(heights[near], 0.f, 150.f));
        }
        add(std::move(s));
        add(std::move(rails));
    }

    void primitive(const Item& it) {
        if (it.mesh.vertices.empty() || lower(it.name) == "playfield_mesh") return;
        // The cabinet and room that are only there for virtual reality.
        const std::string name = lower(it.name);
        if (name.rfind("vr", 0) == 0 || name.rfind("pincab", 0) == 0) return;
        // Baked tables lay a glow overlay per lamp over the base picture ("BM_");
        // lamps are lit our own way.
        if (name.rfind("lm_", 0) == 0) return;
        if (name.find("ballshadow") != std::string::npos) return;  // we draw our own
        if (it.additive) return;  // a light overlay; painted normally it is a black sheet
        // Baked flippers would stand still beside the ones we move.
        const bool baked = name.rfind("bm_", 0) == 0;
        if (baked && name.find("flip") != std::string::npos) return;
        // A baked model holds parts from under the playfield too, which must not
        // be painted over it.
        const bool under = baked && name.find("playfield") == std::string::npos;
        const float* r = it.rotTra;
        const Material m = material(it.material, 0x00a0a0a0);
        const std::string image = usable(it.image);

        struct Point { Vec2 p; float z; SDL_Color color; SDL_FPoint uv; };
        std::vector<Point> points;
        float zMin = 1e9f, zMax = -1e9f;
        for (const MeshVertex& v : it.mesh.vertices) {
            float x = v.x * it.size[0] + r[3], y = v.y * it.size[1] + r[4], z = v.z * it.size[2] + r[5];
            turnModel(it, x, y, z);
            float nx = v.nx, ny = v.ny, nz = v.nz;
            turnModel(it, nx, ny, nz);
            const float len = std::max(1e-3f, std::sqrt(nx * nx + ny * ny + nz * nz));
            const float light = 0.65f + 0.45f * clamp01(nz / len);  // faces seen edge-on are darker
            SDL_Color color = shade(image.empty() ? m.color : tint(m.color), light, m.opacity);
            const auto wrap = [](float t) { return t >= 0 && t <= 1 ? t : t - std::floor(t); };
            points.push_back({{it.center.x + x, it.center.y + y}, z + it.z, color, {wrap(v.u), wrap(v.v)}});
            zMin = std::min(zMin, z + it.z);
            zMax = std::max(zMax, z + it.z);
        }
        // A model centred on a flipper's pivot is part of that flipper.
        int flipper = -1;
        for (int i = 0; i < int(table.items.size()); ++i) {
            const Item& f = table.items[size_t(i)];
            if (f.type == ItemType::Flipper && std::hypot(it.center.x - f.center.x, it.center.y - f.center.y) < 3)
                flipper = i;
        }
        if (flipper >= 0) {
            // Some are saved pointing elsewhere, for the script to turn into
            // place. Turn a long one that is far off to lie along its flipper.
            Vec2 sum{0, 0};
            float reach = 0;
            for (const Point& p : points) {
                sum.x += p.p.x - it.center.x;
                sum.y += p.p.y - it.center.y;
                reach = std::max(reach, std::hypot(p.p.x - it.center.x, p.p.y - it.center.y));
            }
            const float lean = std::hypot(sum.x, sum.y) / float(points.size());
            const float axis = std::atan2(sum.x, -sum.y) / kDegrees;  // 0 = up, clockwise
            const float off = std::remainder(table.items[size_t(flipper)].startAngle - axis, 360.f);
            if (reach > 60 && lean > 25 && std::fabs(off) > 45) {
                const float c = std::cos(off * kDegrees), sn = std::sin(off * kDegrees);
                for (Point& p : points) {
                    const float x = p.p.x - it.center.x, y = p.p.y - it.center.y;
                    p.p = {it.center.x + x * c - y * sn, it.center.y + x * sn + y * c};
                }
            }
        }
        // Painter's algorithm: lowest triangles first.
        struct Face { float z; uint32_t i[3]; };
        // An insert comes as two lenses in one place, lit and unlit. Show the unlit
        // one; lamps are lit our own way.
        float width = 0;
        for (const Point& p : points) width = std::max(width, std::fabs(p.p.x - it.center.x) * 2);
        if (width < 150 && zMax < 5)
            for (const Item& other : table.items)
                if (other.type == ItemType::Primitive && lower(other.name) == name + "off" &&
                    lower(other.image) != lower(it.image))
                    return;
        std::vector<Face> faces;
        for (size_t i = 0; i + 2 < it.mesh.indices.size(); i += 3) {
            const uint32_t a = it.mesh.indices[i], b = it.mesh.indices[i + 1], c = it.mesh.indices[i + 2];
            if (a >= points.size() || b >= points.size() || c >= points.size()) continue;
            const Vec2 pa = points[a].p, pb = points[b].p, pc = points[c].p;
            if (std::fabs((pb.x - pa.x) * (pc.y - pa.y) - (pb.y - pa.y) * (pc.x - pa.x)) < 0.5f) continue;
            const float z = (points[a].z + points[b].z + points[c].z) / 3;
            if (under && z < -2) continue;
            faces.push_back({z, {a, b, c}});
        }
        std::sort(faces.begin(), faces.end(), [](const Face& a, const Face& b) { return a.z < b.z; });
        // One shape for each slice of height, so that the parts of one model sort
        // among those of the others: a big model of many parts would otherwise
        // cover whatever is lower than its highest point. A flipper turns as one.
        constexpr float kSlice = 6;
        for (size_t from = 0; from < faces.size();) {
            const float slice = std::floor(faces[from].z / kSlice);
            size_t to = from;
            float top = -1e9f;
            for (; to < faces.size() && (flipper >= 0 || std::floor(faces[to].z / kSlice) == slice); ++to)
                for (uint32_t i : faces[to].i) top = std::max(top, points[i].z);
            // A model seen at all is seen whole: the slices of an insert reach
            // under the playfield, where shapes are otherwise dropped.
            float at = flipper >= 0 ? zMax : std::min(top, (slice + 1) * kSlice);
            if (zMax >= -1) at = std::max(at, -1.f);
            // A model standing on the playfield, such as a wire ramp on its
            // posts, is drawn under the plastics, except for what stands well
            // clear of them. Lower than that, it may be an apron with cards on it.
            const bool clear = flipper < 0 && slice * kSlice >= 2 * kBallTop;
            Shape s = start(at, clear ? slice * kSlice : zMin);
            s.image = image;
            s.flipper = flipper;
            for (; from < to; ++from)
                for (uint32_t i : faces[from].i) {
                    vertex(s, points[i].p, points[i].color, points[i].uv);
                    s.heights.push_back(std::clamp(points[i].z, 0.f, 150.f));
                }
            add(std::move(s));
        }
    }

    // Insert lettering: many flashers, each a window onto one picture of the whole
    // table. Other flashers are light effects and are left out.
    bool tableSized(const std::string& image) const {
        const auto found = table.images.find(image);
        if (found == table.images.end() || found->second.size() < 24) return false;
        const std::vector<uint8_t>& d = found->second;
        if (d[0] != 0x89 || d[1] != 'P') return false;  // PNG keeps its size at a fixed place
        const auto number = [&](size_t at) { return d[at] << 24 | d[at + 1] << 16 | d[at + 2] << 8 | d[at + 3]; };
        const int width = number(16), height = number(20);
        return height >= 2000 && height > width * 3 / 2;
    }
    void lettering(const Item& it) {
        const std::string image = usable(it.image);
        if (image.empty() || it.points.size() < 3) return;
        int sharing = 0;
        for (const Item& other : table.items)
            sharing += other.type == ItemType::Flasher && other.visible && lower(other.image) == image;
        if (sharing < 10 || !tableSized(image)) return;
        const float w = table.right - table.left, h = table.bottom - table.top;
        std::vector<Vec2> outline = spline(it.points, true);
        if (outline.size() > 3) outline.pop_back();
        for (const Vec2& p : outline)  // one outlined apart from the others is not world-aligned
            if (p.x < table.left || p.x > table.right || p.y < table.top || p.y > table.bottom) return;
        Shape s = start(0.3f, 0);
        s.image = image;
        s.sharp = true;
        fill(s, outline, [&](Vec2 v) {
            return SDL_Vertex{{v.x, v.y}, {255, 255, 255, 255}, {(v.x - table.left) / w, (v.y - table.top) / h}};
        });
        add(std::move(s));
    }

    // Only those that add light: the others are text and decoration, much of it
    // for virtual reality or a desktop backdrop.
    void flash(const Item& it) {
        const std::string name = lower(it.name);
        if (!it.additive || it.points.size() < 3 || it.z > 500) return;
        if (name.rfind("vr", 0) == 0 || name.rfind("bg", 0) == 0 || name.rfind("dt", 0) == 0) return;
        const std::string image = usable(it.image);
        if (image.empty() && !it.image.empty()) return;
        std::vector<Vec2> outline = spline(it.points, true);
        if (outline.size() > 3) outline.pop_back();
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        const float c = std::cos(it.rotation * kDegrees), sn = std::sin(it.rotation * kDegrees);
        for (Vec2& p : outline) {
            if (it.rotation != 0) {
                const float x = p.x - it.center.x, y = p.y - it.center.y;
                p = {it.center.x + x * c - y * sn, it.center.y + x * sn + y * c};
            }
            if (p.x < table.left - 100 || p.x > table.right + 100 || p.y < table.top - 100 || p.y > table.bottom + 100)
                return;
            x0 = std::min(x0, p.x), x1 = std::max(x1, p.x), y0 = std::min(y0, p.y), y1 = std::max(y1, p.y);
        }
        if (image.empty() && x1 - x0 > 300) return;  // a plain sheet would wash the table out
        Shape s = start(it.z, std::max(0.f, it.z));
        s.image = image;
        const float w = std::max(1.f, x1 - x0), h = std::max(1.f, y1 - y0);
        fill(s, outline, [&](Vec2 v) {
            const SDL_FPoint uv = it.wrapImage ? SDL_FPoint{(v.x - x0) / w, (v.y - y0) / h} : overTable(v);
            return SDL_Vertex{{v.x, v.y}, {255, 255, 255, 255}, uv};
        });
        add(std::move(s));
    }

    void decal(const Item& it) {
        const std::string image = usable(it.image);
        if (image.empty()) return;
        float z = 0;
        for (const Item& other : table.items)
            if (!it.surface.empty() && other.name == it.surface) z = other.heightTop;
        Shape s = start(z + 0.5f, z);
        s.image = image;
        const float w = it.width / 2, h = it.decalHeight / 2;
        const float c = std::cos(it.rotation * kDegrees), sn = std::sin(it.rotation * kDegrees);
        const Vec2 corner[4] = {{-w, -h}, {w, -h}, {w, h}, {-w, h}};
        const SDL_FPoint uv[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        for (int i = 0; i < 4; ++i)
            s.vertices.push_back({{it.center.x + corner[i].x * c - corner[i].y * sn,
                                   it.center.y + corner[i].x * sn + corner[i].y * c},
                                  {255, 255, 255, 255},
                                  uv[i]});
        s.indices = {0, 1, 2, 0, 2, 3};
        add(std::move(s));
    }

    void other(const Item& it, int index) {
        switch (it.type) {
            case ItemType::Bumper: {
                const Material cap = material(it.material, 0x000080ff);
                Shape s = start(45, 0);
                for (float h = 5; h <= 45; h += 8) {
                    const size_t from = s.vertices.size();
                    disc(s, it.center, it.radius * 0.85f, shade(cap.color, 0.45f, 1));
                    s.heights.resize(from);
                    s.heights.resize(s.vertices.size(), h);
                }
                const size_t top = s.vertices.size();
                disc(s, it.center, it.radius * 1.1f, {60, 60, 65, 255});
                disc(s, it.center, it.radius, {215, 215, 220, 255});
                disc(s, it.center, it.radius * 0.7f, shade(cap.color, 1, 1));
                s.heights.resize(top);
                s.heights.resize(s.vertices.size(), 45);
                add(std::move(s));
                break;
            }
            case ItemType::Kicker: {
                if (it.unseen) break;
                Shape s = start(1, 0);
                disc(s, it.center, it.radius * 1.2f, {150, 150, 155, 255});
                disc(s, it.center, it.radius, {25, 22, 20, 255});
                add(std::move(s));
                break;
            }
            case ItemType::Trigger: {  // a wire the ball rolls over
                Shape s = start(1, 0);
                line(s, {it.center.x, it.center.y - it.radius}, {it.center.x, it.center.y + it.radius}, 6,
                     {170, 170, 180, 255});
                add(std::move(s));
                break;
            }
            case ItemType::HitTarget: {
                const Material m = material(it.material, 0x0030c0ff);
                const Vec2 a = polar(it.center, it.rotation + 90, it.width / 2);
                const Vec2 b = polar(it.center, it.rotation - 90, it.width / 2);
                Shape s = start(50, 0);
                s.item = index;
                for (float h = 5; h < 50; h += 9) {
                    line(s, a, b, 12, {50, 45, 40, 255});
                    s.heights.resize(s.vertices.size(), h);
                }
                line(s, a, b, 16, {50, 45, 40, 255});
                line(s, a, b, 9, shade(m.color, 1, 1));
                s.heights.resize(s.vertices.size(), 50);
                add(std::move(s));
                break;
            }
            case ItemType::Gate:
            case ItemType::Spinner: {
                Shape s = start(30, 0);
                line(s, polar(it.center, it.rotation + 90, it.length / 2),
                     polar(it.center, it.rotation - 90, it.length / 2), it.type == ItemType::Gate ? 6 : 14,
                     {190, 190, 200, 230});
                add(std::move(s));
                break;
            }
            default: break;
        }
    }
};
}  // namespace

std::vector<Shape> buildFlash(const Table& table, const Item& item, int index) {
    Builder b{table, {}, {}};
    b.flash(item);
    for (Shape& s : b.shapes) s.source = index;
    return std::move(b.shapes);
}

std::vector<Shape> buildModel(const Table& table, const Item& item, int index) {
    Builder b{table, {}, {}};
    b.primitive(item);
    for (Shape& s : b.shapes) s.source = index;
    b.shapes.erase(std::remove_if(b.shapes.begin(), b.shapes.end(), [](const Shape& s) { return s.z < -1; }),
                   b.shapes.end());
    return std::move(b.shapes);
}

std::vector<Shape> buildScene(const Table& table) {
    Builder b{table, {}, {}};
    for (const Item& it : table.items) {
        const auto outline = it.type == ItemType::Wall ? wallOutline(it) : std::vector<Vec2>();
        if (isRail(it, outline) && it.heightTop >= kBallTop) b.rails.push_back(outline);
    }
    b.offTable();
    for (int i = 0; i < int(table.items.size()); ++i) {
        const Item& it = table.items[size_t(i)];
        const size_t first = b.shapes.size();
        switch (it.type) {
            case ItemType::Wall: b.wall(it, i); break;
            case ItemType::Rubber: b.rubber(it); break;
            case ItemType::Ramp: b.ramp(it); break;
            case ItemType::Primitive: b.primitive(it); break;
            case ItemType::Decal: b.decal(it); break;
            case ItemType::Flasher: b.lettering(it); break;
            default: b.other(it, i); break;
        }
        for (size_t k = first; k < b.shapes.size(); ++k) b.shapes[k].source = i;
    }
    // What is under the playfield cannot be seen from above.
    b.shapes.erase(std::remove_if(b.shapes.begin(), b.shapes.end(), [](const Shape& s) { return s.z < -1; }),
                   b.shapes.end());
    std::stable_sort(b.shapes.begin(), b.shapes.end(), [](const Shape& x, const Shape& y) {
        return x.z != y.z ? x.z < y.z : x.area > y.area;
    });
    return std::move(b.shapes);
}
