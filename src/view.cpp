// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
#include "view.hpp"
#include "log.hpp"
#include "screen.hpp"
#include "rom.hpp"
#include <map>
#include "font.hpp"
#include <SDL_image.h>
#include <algorithm>
#include <array>
#include <cmath>
#include "shapes.hpp"

namespace {
constexpr float kDegrees = 3.14159265f / 180.f;
// The Pi 3 GPU cannot take textures larger than 2048; half of that also saves RAM.
// Below this a ball counts as on the playfield, and what is higher than this
// is taken to be over such a ball.
constexpr float kOnFloor = 3;
constexpr float kOverBall = 1.2f * Physics::kBallRadius;
constexpr int kMaxTexture = 1024;
constexpr int kPlayfieldTexture = 2048;  // stays sharp when zoomed in
constexpr int kAtlasTexture = 4096;
// A screen of 720 lines or so shows no more than these.
constexpr int kSmallScreen = 800;
constexpr int kSmallPlayfield = 1280;
constexpr int kSmallAtlas = 2048;

// The largest side a picture is worth loading with on this screen. A table that
// would not fit in memory has them one size down: a 1080p screen those of a
// 720p one, and a 720p screen those of a 480p one.
int detail(SDL_Renderer* renderer, int wanted, bool tight) {
    int w = 0, h = 0;
    const bool small = SDL_GetRendererOutputSize(renderer, &w, &h) == 0 && std::min(w, h) <= kSmallScreen;
    if (!small && !tight) return wanted;
    const int fit = std::min(wanted, wanted > kPlayfieldTexture ? kSmallAtlas : kSmallPlayfield);
    return small && tight ? fit * 2 / 3 : fit;
}

// The width and height of a picture, from its header alone.
SDL_Point pictureSize(const std::vector<uint8_t>& d) {
    const auto byte = [&](size_t i) { return i < d.size() ? int(d[i]) : 0; };
    const auto big = [&](size_t i, int n) { int v = 0; for (int k = 0; k < n; ++k) v = v << 8 | byte(i + size_t(k)); return v; };
    const auto little = [&](size_t i, int n) { int v = 0; for (int k = n - 1; k >= 0; --k) v = v << 8 | byte(i + size_t(k)); return v; };
    const auto is = [&](size_t at, const char* what) { return d.size() >= at + 4 && !std::memcmp(d.data() + at, what, 4); };
    if (is(0, "\x89PNG")) return {big(16, 4), big(20, 4)};
    if (is(8, "WEBP")) {
        if (is(12, "VP8X")) return {little(24, 3) + 1, little(27, 3) + 1};
        if (is(12, "VP8L")) return {(little(21, 4) & 0x3fff) + 1, (little(21, 4) >> 14 & 0x3fff) + 1};
        return {little(26, 2) & 0x3fff, little(28, 2) & 0x3fff};
    }
    if (byte(0) == 'B' && byte(1) == 'M') return {little(18, 4), std::abs(little(22, 4))};
    if (byte(0) == 0xff && byte(1) == 0xd8)
        for (size_t i = 2; i + 9 < d.size();) {
            const int marker = byte(i + 1);
            if (byte(i) != 0xff) ++i;
            else if (marker >= 0xc0 && marker <= 0xcf && marker != 0xc4 && marker != 0xc8 && marker != 0xcc)
                return {big(i + 7, 2), big(i + 5, 2)};
            else i += 2 + size_t(marker >= 0xd0 && marker <= 0xd9 ? 0 : big(i + 2, 2));
        }
    return {2048, 2048};
}
constexpr float kCachedPixels = 8e6f;    // of each cached layer
// The tilt shortens the table's length and lifts whatever stands above it.
constexpr float kTilt = 0.86f, kLift = 0.5f;
constexpr float kHeadroom = 60;  // table units kept free above the far end

Vec2 polar(Vec2 c, float degrees, float r) {  // 0 = up, clockwise
    return {c.x + std::sin(degrees * kDegrees) * r, c.y - std::cos(degrees * kDegrees) * r};
}

// A smaller copy, each pixel the average of those it covers. It reads a row at a
// time: a full-size copy of a large picture can be more than a small machine has.
SDL_Surface* shrink(SDL_Surface* from, int w, int h) {
    SDL_Surface* to = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!to) return nullptr;
    std::vector<uint32_t> row(static_cast<size_t>(from->w));
    std::vector<uint64_t> sum(static_cast<size_t>(w) * 5);  // red, green, blue by alpha, alpha, pixels
    for (int y = 0, sy = 0; y < h; ++y) {
        std::fill(sum.begin(), sum.end(), 0);
        for (const int end = int(int64_t(y + 1) * from->h / h); sy < end; ++sy) {
            SDL_ConvertPixels(from->w, 1, from->format->format,
                              static_cast<const uint8_t*>(from->pixels) + sy * from->pitch, from->pitch,
                              SDL_PIXELFORMAT_ARGB8888, row.data(), from->w * 4);
            for (int x = 0; x < from->w; ++x) {
                const uint32_t p = row[size_t(x)], a = p >> 24;
                uint64_t* s = &sum[size_t(int64_t(x) * w / from->w) * 5];
                s[0] += ((p >> 16) & 255) * a;
                s[1] += ((p >> 8) & 255) * a;
                s[2] += (p & 255) * a;
                s[3] += a;
                s[4] += 1;
            }
        }
        uint32_t* out = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(to->pixels) + y * to->pitch);
        for (int x = 0; x < w; ++x) {
            const uint64_t* s = &sum[size_t(x) * 5];
            const uint64_t a = s[3];
            out[x] = !a ? 0
                        : uint32_t(a / s[4]) << 24 | uint32_t(s[0] / a) << 16 | uint32_t(s[1] / a) << 8 |
                              uint32_t(s[2] / a);
        }
    }
    return to;
}

SDL_Texture* loadTexture(SDL_Renderer* renderer, const std::vector<uint8_t>& file, int limit,
                         float gamma = 1) {
    if (file.empty()) return nullptr;
    SDL_Surface* raw = IMG_Load_RW(SDL_RWFromConstMem(file.data(), int(file.size())), 1);
    if (!raw) { SDL_Log("playfield image: %s", IMG_GetError()); return nullptr; }
    const float k = std::min(1.f, float(limit) / std::max(raw->w, raw->h));
    const int w = std::max(1, int(raw->w * k)), h = std::max(1, int(raw->h * k));
    Uint32 colorKey = 0;
    SDL_Surface* rgba = nullptr;
    // Palettes and colour keys need SDL's own conversion first.
    if (k < 1.f && !SDL_ISPIXELFORMAT_INDEXED(raw->format->format) && SDL_GetColorKey(raw, &colorKey) != 0) {
        rgba = shrink(raw, w, h);
        SDL_FreeSurface(raw);
    } else {
        rgba = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_ARGB8888, 0);
        SDL_FreeSurface(raw);
        if (rgba && k < 1.f) {
            SDL_Surface* small = shrink(rgba, w, h);
            SDL_FreeSurface(rgba);
            rgba = small;
        }
    }
    if (!rgba) return nullptr;
    if (gamma != 1) {  // brighten, once, instead of on every frame
        uint8_t table[256];
        for (int i = 0; i < 256; ++i) table[i] = uint8_t(std::lround(255 * std::pow(i / 255.f, gamma)));
        for (int y = 0; y < rgba->h; ++y) {
            uint32_t* row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(rgba->pixels) + y * rgba->pitch);
            for (int x = 0; x < rgba->w; ++x) {
                const uint32_t p = row[x];
                row[x] = (p & 0xff000000) | uint32_t(table[(p >> 16) & 255]) << 16 |
                         uint32_t(table[(p >> 8) & 255]) << 8 | table[p & 255];
            }
        }
    }
    SDL_Texture* texture = SDL_CreateTextureFromSurface(renderer, rgba);
    SDL_FreeSurface(rgba);
    if (texture) SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    return texture;
}
}  // namespace

namespace {
std::string lowered(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
}  // namespace

View::View(SDL_Renderer* renderer, const Table& table)
    : renderer_(renderer), table_(table), scene_(buildScene(table)) {
    for (const Item& it : table.items) baked_ = baked_ || lowered(it.name).rfind("bm_", 0) == 0;
    drawn_.resize(table.items.size());
    shaped_.resize(table.items.size(), false);
    for (size_t i = 0; i < table.items.size(); ++i)
        drawn_[i].visible = table.items[i].visible, drawn_[i].image = lowered(table.items[i].image);
    // Lettering is part of the artwork; the other flashers are light effects.
    std::vector<bool> lettered(table.items.size(), false);
    for (const Shape& shape : scene_)
        if (shape.source >= 0) lettered[size_t(shape.source)] = shaped_[size_t(shape.source)] = true;
    for (int i = 0; i < int(table.items.size()); ++i)
        if (table.items[size_t(i)].type == ItemType::Flasher && !lettered[size_t(i)])
            for (Shape& shape : buildFlash(table, table.items[size_t(i)], i)) flashes_.push_back(std::move(shape));
    measure();
    makeChrome();
    for (const Item& it : table.items) raised_.push_back(it.type == ItemType::Light && raised(it));
    // Everything the table will show: what its parts and flashers use, and what
    // the script swaps in while playing, such as a part lit by a flasher. The
    // latter are read now too: a large picture takes a lot of memory and
    // seconds to unpack, and a mode may want several at once.
    std::map<std::string, bool> needed;  // and whether to keep it large
    for (const Shape& shape : scene_) needed[shape.image] = needed[shape.image] || shape.sharp;
    for (const Shape& shape : flashes_) needed.try_emplace(shape.image, false);
    const std::string script = lowered(table.script);
    for (const auto& [name, data] : table.images)
        if (!name.empty() && script.find('"' + name + '"') != std::string::npos) needed.try_emplace(name, false);
    needed.erase("");
    tight_ = wontFit(needed);
    const char* coarse = std::getenv("VXPINBALL_COARSE");  // for testing: 1 or 0
    coarse_ = coarse ? std::atoi(coarse) != 0 : tight_ || logfile::total() < 1536;
    playfield_ = loadTexture(renderer, table.playfield, detail(renderer, kPlayfieldTexture, tight_));
    for (const auto& [name, sharp] : needed) texture(name, sharp);
    loaded_ = true;
}

// Finds the size each picture should be loaded at to give about a pixel of it to
// each unit of table it covers. One holding the parts of the whole table needs to
// be many times larger than one holding a single part.
void View::measure() {
    std::map<std::string, std::vector<std::pair<float, float>>> found;  // size wanted, by area drawn
    for (const Shape& shape : scene_) {
        if (shape.image.empty()) continue;
        auto& sizes = found[shape.image];
        for (size_t i = 0; i + 2 < shape.indices.size(); i += 3) {
            const SDL_Vertex& a = shape.vertices[size_t(shape.indices[i])];
            const SDL_Vertex& b = shape.vertices[size_t(shape.indices[i + 1])];
            const SDL_Vertex& c = shape.vertices[size_t(shape.indices[i + 2])];
            const auto area = [](SDL_FPoint p, SDL_FPoint q, SDL_FPoint r) {
                return std::fabs((q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x)) / 2;
            };
            const float drawn = area(a.position, b.position, c.position);
            const float part = area(a.tex_coord, b.tex_coord, c.tex_coord);
            if (drawn > 1 && part > 1e-9f) sizes.push_back({std::sqrt(drawn / part), drawn});
        }
    }
    for (auto& [name, sizes] : found) {
        std::sort(sizes.begin(), sizes.end());
        float total = 0, sum = 0;
        for (const auto& s : sizes) total += s.second;
        // Enough for three quarters of the area drawn; steep faces ask for absurd sizes.
        for (const auto& s : sizes)
            if ((sum += s.second) >= total * 0.75f) {
                wanted_[name] = int(std::min(s.first, float(kAtlasTexture)));
                break;
            }
    }
}

// Loaded when first needed.
int View::sizeFor(const std::string& name, bool sharp) const {
    // A baked atlas holds the whole table.
    int limit = name.rfind("vlm.", 0) == 0 ? kMaxTexture * 2 : sharp ? kPlayfieldTexture : kMaxTexture / 2;
    const auto wanted = wanted_.find(name);
    if (wanted != wanted_.end()) limit = std::max(limit, wanted->second);
    limit = detail(renderer_, limit, tight_);
    SDL_RendererInfo info{};
    if (SDL_GetRendererInfo(renderer_, &info) == 0 && info.max_texture_width > 0)
        limit = std::min(limit, info.max_texture_width);
    return limit;
}

// Whether the table at full quality would leave the machine short of memory.
// A rough sum in MB of what is still to be taken: the pictures, the cached
// layers, the sounds, and the script and machine program.
bool View::wontFit(const std::map<std::string, bool>& needed) const {
    // Set by what a Pi 3 was measured to use. The graphics driver holds a copy
    // of each picture besides the one in graphics memory.
    constexpr long kEngine = 280, kSounds = 96, kSpare = 160;
    if (const char* set = std::getenv("VXPINBALL_TIGHT")) return std::atoi(set) != 0;
    const long free = logfile::free();
    if (free < 0) return false;
    const auto bytes = [&](const std::vector<uint8_t>& data, int limit) {
        const SDL_Point size = pictureSize(data);
        const double k = std::min(1.0, double(limit) / std::max({size.x, size.y, 1}));
        return double(size.x) * size.y * k * k * 4;
    };
    double pictures = bytes(table_.playfield, detail(renderer_, kPlayfieldTexture, false));
    for (const auto& [name, sharp] : needed) {
        const auto data = table_.images.find(name);
        if (data != table_.images.end()) pictures += bytes(data->second, sizeFor(name, sharp));
    }
    int w = 0, h = 0;
    SDL_GetRendererOutputSize(renderer_, &w, &h);
    const long layers = long(3.0 * 4 * std::min(double(kCachedPixels), 4.0 * w * h) / 1048576);
    double sound = 0;  // unpacked, and kept at half the rate
    for (const auto& [name, data] : table_.sounds)
        sound += data.size() * (data.size() > 4 && !std::memcmp(data.data(), "RIFF", 4) ? 0.5 : 5.0);
    const long sounds = std::min(long(sound / 1048576), kSounds);
    const long need = 2 * long(pictures / 1048576) + layers + sounds + kEngine;
    const bool tight = need + kSpare > free;
    logfile::line("memory: pictures %ld, layers %ld, sounds %ld MB; about %ld MB to come, %ld free: %s",
                  long(pictures / 1048576), layers, sounds, need, free,
                  tight ? "lower picture and sound quality" : "full quality");
    return tight;
}

SDL_Texture* View::texture(const std::string& name, bool sharp) {
    if (name.empty()) return nullptr;
    auto found = textures_.find(name);
    if (found != textures_.end()) return found->second;
    const auto data = table_.images.find(name);
    // A baked picture leaves most of its brightness to overlays we do not draw.
    const float gamma = name.rfind("vlm.", 0) == 0 ? 0.65f : 1.f;
    const int limit = sizeFor(name, sharp);
    SDL_Texture* loaded =
        data == table_.images.end() ? nullptr : loadTexture(renderer_, data->second, limit, gamma);
    textures_[name] = loaded;
    if (loaded_ && loaded) logfile::line("picture %s read during play", name.c_str());
    return loaded;
}

View::~View() {
    SDL_DestroyTexture(lightMap_);
    SDL_DestroyTexture(chrome_);
    SDL_DestroyTexture(patch_);
    for (auto& [name, texture] : textures_)
        if (texture) SDL_DestroyTexture(texture);
    for (SDL_Texture* layer : layers_)
        if (layer) SDL_DestroyTexture(layer);
    if (playfield_) SDL_DestroyTexture(playfield_);
}

// Fades a one-pixel rim around the outline of a mesh, so edges are not jagged.
std::vector<std::array<int, 3>> View::outline(const std::vector<SDL_Vertex>& v, const std::vector<int>& indices) {
    // An edge on the outline belongs to only one triangle.
    using Point = std::pair<int, int>;
    std::map<std::pair<Point, Point>, std::array<int, 4>> edges;  // uses, ends, third corner
    auto key = [&](int i) {
        return Point(int(std::lround(v[size_t(i)].position.x * 8)), int(std::lround(v[size_t(i)].position.y * 8)));
    };
    for (size_t t = 0; t + 2 < indices.size(); t += 3)
        for (int e = 0; e < 3; ++e) {
            const int a = indices[t + e], b = indices[t + (e + 1) % 3], c = indices[t + (e + 2) % 3];
            auto& entry = edges[std::minmax(key(a), key(b))];
            entry = {entry[0] + 1, a, b, c};
        }
    std::vector<std::array<int, 3>> found;
    for (const auto& [k, entry] : edges)
        if (entry[0] == 1) found.push_back({entry[1], entry[2], entry[3]});
    return found;
}

void View::feather(const std::vector<SDL_Vertex>& v, const std::vector<std::array<int, 3>>& edges,
                   SDL_Texture* texture) {
    std::vector<SDL_Vertex> rim;
    for (const std::array<int, 3>& edge : edges) {
        const SDL_Vertex a = v[size_t(edge[0])], b = v[size_t(edge[1])], c = v[size_t(edge[2])];
        float nx = b.position.y - a.position.y, ny = a.position.x - b.position.x;
        const float len = std::hypot(nx, ny);
        if (len <= 0) continue;
        nx /= len;
        ny /= len;
        if (nx * (c.position.x - a.position.x) + ny * (c.position.y - a.position.y) > 0) nx = -nx, ny = -ny;
        SDL_Vertex a2 = a, b2 = b;
        a2.position = {a.position.x + nx, a.position.y + ny};
        b2.position = {b.position.x + nx, b.position.y + ny};
        a2.color.a = b2.color.a = 0;
        rim.insert(rim.end(), {a, b, b2, a, b2, a2});
    }
    if (!rim.empty()) submit(texture, rim.data(), int(rim.size()), nullptr, 0);
}

// Draws triangles, or while a batch is open keeps them, to go to the graphics
// chip with all those after them that use the same picture.
void View::submit(SDL_Texture* texture, const SDL_Vertex* v, int count, const int* indices, int used) {
    if (!batching_) {
        SDL_RenderGeometry(renderer_, texture, v, count, indices, used);
        return;
    }
    if (texture != batchTexture_) drawBatch();
    batchTexture_ = texture;
    const int first = int(batch_.size());
    batch_.insert(batch_.end(), v, v + count);
    for (int i = 0, n = indices ? used : count; i < n; ++i) batchIndices_.push_back(first + (indices ? indices[i] : i));
}

void View::drawBatch() {
    if (!batchIndices_.empty())
        SDL_RenderGeometry(renderer_, batchTexture_, batch_.data(), int(batch_.size()), batchIndices_.data(),
                           int(batchIndices_.size()));
    batch_.clear();
    batchIndices_.clear();
}

void View::render(const Shape& shape, bool smooth, float turn, Vec2 pivot, const std::string* image) {
    std::vector<SDL_Vertex> vertices = shape.vertices;
    const float c = std::cos(turn * kDegrees), s = std::sin(turn * kDegrees);
    for (size_t i = 0; i < vertices.size(); ++i) {
        SDL_Vertex& v = vertices[i];
        Vec2 p{v.position.x, v.position.y};
        if (turn != 0) {
            const float x = p.x - pivot.x, y = p.y - pivot.y;
            p = {pivot.x + x * c - y * s, pivot.y + x * s + y * c};
        }
        v.position = map(p, shape.heights.empty() ? shape.height : shape.heights[i]);
    }
    SDL_Texture* texture = nullptr;
    if (image && !shape.image.empty()) {
        texture = this->texture(*image);
    }
    // A part given a picture we cannot load keeps its own, rather than go white.
    if (!texture) texture = this->texture(shape.image);
    submit(texture, vertices.data(), int(vertices.size()), shape.indices.data(), int(shape.indices.size()));
    if (!smooth) return;
    if (!shape.rimmed) shape.rim = outline(vertices, shape.indices), shape.rimmed = true;
    feather(vertices, shape.rim, texture);
}

bool View::cached(const Moment&, const Shape& shape) const {
    return shape.source < 0 || drawn_[size_t(shape.source)].visible;
}

SDL_FRect View::bounds(const Shape& shape) const {
    if (shape.box.w >= 0) return shape.box;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (size_t i = 0; i < shape.vertices.size(); ++i) {
        const SDL_FPoint& p = shape.vertices[i].position;
        const float height = shape.heights.empty() ? shape.height : shape.heights[i];
        const float x = p.x - table_.left, y = (p.y - table_.top) * kTilt + kHeadroom - height * kLift;
        x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
    }
    return shape.box = {x0, y0, std::max(0.f, x1 - x0), std::max(0.f, y1 - y0)};
}

// The triangles of a shape that touch a patch; a large mesh has few in a small one.
Shape View::within(const Shape& shape, const SDL_FRect& patch) const {
    Shape part;
    part.z = shape.z, part.aboveBall = shape.aboveBall, part.source = shape.source;
    part.height = shape.height, part.image = shape.image, part.sharp = shape.sharp;
    const auto at = [&](int i) {
        const SDL_FPoint& p = shape.vertices[size_t(i)].position;
        const float height = shape.heights.empty() ? shape.height : shape.heights[size_t(i)];
        return SDL_FPoint{p.x - table_.left, (p.y - table_.top) * kTilt + kHeadroom - height * kLift};
    };
    for (size_t t = 0; t + 2 < shape.indices.size(); t += 3) {
        const SDL_FPoint a = at(shape.indices[t]), b = at(shape.indices[t + 1]), c = at(shape.indices[t + 2]);
        if (std::min({a.x, b.x, c.x}) > patch.x + patch.w + 4 || std::max({a.x, b.x, c.x}) < patch.x - 4 ||
            std::min({a.y, b.y, c.y}) > patch.y + patch.h + 4 || std::max({a.y, b.y, c.y}) < patch.y - 4)
            continue;
        for (size_t k = t; k < t + 3; ++k) {
            const size_t i = size_t(shape.indices[k]);
            part.indices.push_back(int(part.vertices.size()));
            part.vertices.push_back(shape.vertices[i]);
            if (!shape.heights.empty()) part.heights.push_back(shape.heights[i]);
        }
    }
    return part;
}

// Seen from above, a plate turning about its axis narrows; a gate also lifts.
Shape View::swung(const Shape& shape, float degrees) const {
    const Item& it = table_.items[size_t(shape.source)];
    Shape turned = shape;
    turned.box = {0, 0, -1, -1};
    const float angle = degrees * kDegrees;
    const float narrow = std::max(0.2f, std::fabs(std::cos(angle)));
    const Vec2 axis{std::sin((it.rotation + 90) * kDegrees), -std::cos((it.rotation + 90) * kDegrees)};
    for (SDL_Vertex& p : turned.vertices) {
        const float dx = p.position.x - it.center.x, dy = p.position.y - it.center.y;
        const float along = dx * axis.x + dy * axis.y;
        const float ax = axis.x * along, ay = axis.y * along;
        p.position = {it.center.x + ax + (dx - ax) * narrow, it.center.y + ay + (dy - ay) * narrow};
    }
    if (it.type == ItemType::Gate) turned.height += 20 * std::fabs(std::sin(angle));
    return turned;
}

// Brings the parts up to date with the script, and notes which patches of the
// artwork that and any swinging gate leave out of date.
void View::follow(const Moment& game) {
    for (int i = 0; i < int(table_.items.size()); ++i) {
        const Item& it = table_.items[size_t(i)];
        if (!shaped_[size_t(i)]) continue;
        Drawn& d = drawn_[size_t(i)];
        const auto stain = [&] {
            for (const Shape& shape : scene_)
                if (shape.source == i) stale_.push_back(bounds(shape));
        };
        if (it.type == ItemType::Gate || it.type == ItemType::Spinner) {
            const float angle = game.swing(i);
            float& at = swings_[i];
            if (std::fabs(angle - at) >= 3 || (angle == 0 && at != 0)) {
                for (const Shape& shape : scene_)
                    if (shape.source == i) {
                        stale_.push_back(bounds(swung(shape, at)));
                        stale_.push_back(bounds(swung(shape, angle)));
                    }
                at = angle;
            }
        }
        const Look look = game.look(i);
        const bool visible = game.changed(i) ? game.visible(i) : it.visible;
        const std::string image = game.changed(i) ? game.image(i) : lowered(it.image);
        const int opacity = look.opacity < 0 ? -1 : int(std::lround(look.opacity * 8));
        const int glow = int(std::lround(look.glow * 8));
        if (visible != d.visible || image != d.image || opacity != d.opacity || glow != d.glow || look.color != d.color) {
            d.visible = visible, d.image = image, d.opacity = opacity, d.glow = glow, d.color = look.color;
            stain();
        }
        if (it.type != ItemType::Primitive) continue;
        const unsigned moves = game.moves(i);
        if (moves == d.moves) continue;
        d.moves = moves;
        // Those on a flipper's pivot turn with the flipper as it is.
        const bool onFlipper = std::any_of(table_.items.begin(), table_.items.end(), [&](const Item& f) {
            return f.type == ItemType::Flipper && std::hypot(it.center.x - f.center.x, it.center.y - f.center.y) < 3;
        });
        if (onFlipper) continue;
        Item posed = it;
        game.pose(posed, i);
        std::vector<Shape> built = buildModel(table_, posed, i);
        std::vector<const Shape*> old;
        for (const Shape& s : scene_)
            if (s.source == i) old.push_back(&s);
        bool same = old.size() == built.size();
        for (size_t k = 0; same && k < built.size(); ++k) {
            const Shape &a = *old[k], &b = built[k];
            same = a.vertices.size() == b.vertices.size() && std::fabs(a.height - b.height) < 1.5f;
            for (size_t n = 0; same && n < a.vertices.size(); ++n)
                same = std::fabs(a.vertices[n].position.x - b.vertices[n].position.x) < 1.5f &&
                       std::fabs(a.vertices[n].position.y - b.vertices[n].position.y) < 1.5f;
        }
        if (same) continue;
        stain();
        scene_.erase(std::remove_if(scene_.begin(), scene_.end(), [&](const Shape& s) { return s.source == i; }),
                     scene_.end());
        for (Shape& shape : built) {
            stale_.push_back(bounds(shape));
            const auto at = std::upper_bound(scene_.begin(), scene_.end(), shape, [](const Shape& x, const Shape& y) {
                return x.z != y.z ? x.z < y.z : x.area > y.area;
            });
            scene_.insert(at, std::move(shape));
        }
    }
}

// Light the flashers throw, added over the finished picture.
void View::flash(const Moment& game, bool high) {
    for (const Shape& shape : flashes_) {
        const Flash f = game.flash(shape.source);
        if (f.strength < 0.02f || (shape.z + f.lift >= 2 * Physics::kBallRadius) != high) continue;
        Shape lit = shape;
        const std::string& image = drawn_[size_t(shape.source)].image;
        if (game.changed(shape.source) && !image.empty() && texture(image)) lit.image = image;
        // A wide one lights a whole area of the table: kept faint, or it washes
        // the artwork out.
        const SDL_FRect b = bounds(shape);
        const float spread = std::clamp(150 / std::max({b.w, b.h, 1.f}), 0.12f, 1.f);
        for (SDL_Vertex& p : lit.vertices)
            p.color = {Uint8(f.color), Uint8(f.color >> 8), Uint8(f.color >> 16), Uint8(150 * spread * f.strength)};
        SDL_Texture* picture = texture(lit.image);
        SDL_BlendMode before = SDL_BLENDMODE_BLEND;
        if (picture) SDL_GetTextureBlendMode(picture, &before), SDL_SetTextureBlendMode(picture, SDL_BLENDMODE_ADD);
        else SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_ADD);
        lit.box.w = -1;  // measured where it was
        if (f.turn != 0 || f.squash != 1) {
            const Vec2 c = table_.items[size_t(shape.source)].center;
            const float cs = std::cos(f.turn * kDegrees), sn = std::sin(f.turn * kDegrees);
            for (SDL_Vertex& p : lit.vertices) {
                const float x = p.position.x - c.x, y = (p.position.y - c.y) * f.squash;
                p.position = {c.x + x * cs - y * sn, c.y + x * sn + y * cs};
            }
        }
        for (SDL_Vertex& p : lit.vertices) p.position.x += f.shift.x, p.position.y += f.shift.y;
        lit.height += f.lift;
        for (float& h : lit.heights) h += f.lift;
        render(lit);
        if (picture) SDL_SetTextureBlendMode(picture, before);
        else SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    }
}

// Draws again, over a ball, the artwork that is above it where it is: wire
// rails, ramps, plastics and the apron, but not what it is rolling on.
void View::cover(const Moment& game, const Ball& ball) {
    constexpr float kR = Physics::kBallRadius;
    const SDL_FPoint c = map(ball.pos, ball.z + kR);
    const float r = kR * scale_ + 1;
    // As dim as the room has made the rest of the picture.
    const int dim = !lighting_ ? 255 : baked_ ? 235 : 188;
    // On the playfield, as it mostly is, what is over it is already painted.
    if (ball.z < kOnFloor && layers_[2] && layerWidth_ > 0 && layerHeight_ > 0) {
        std::vector<SDL_Vertex> disc;
        std::vector<int> fan;
        const float wide = std::max(1.f, table_.right - table_.left) * scale_, high = tableHeight() * scale_;
        const auto put = [&](float dx, float dy) {
            disc.push_back({{c.x + dx, c.y + dy},
                            {Uint8(dim), Uint8(dim), Uint8(dim), 255},  // a texture's own tint is not used here
                            {std::clamp((c.x + dx - offsetX_) / wide, 0.f, 1.f),
                             std::clamp((c.y + dy - offsetY_) / high, 0.f, 1.f)}});
        };
        put(0, 0);
        for (int k = 0; k <= 24; ++k)
            put(r * std::cos(6.2831853f * float(k) / 24), r * std::sin(6.2831853f * float(k) / 24));
        for (int k = 1; k <= 24; ++k) fan.insert(fan.end(), {0, k, k + 1});
        SDL_RenderGeometry(renderer_, layers_[2], disc.data(), int(disc.size()), fan.data(), int(fan.size()));
        return;
    }
    // Higher up, such as on a ramp, it is put together here. Drawn apart, at twice the size, and then laid over the ball as a disc, so
    // that nothing around the ball is painted twice.
    const int side = int(std::ceil(4 * r)) + 2;
    if (!patch_ || side != patchSide_) {
        SDL_DestroyTexture(patch_);
        patch_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, side, side);
        if (!patch_) return;
        // Drawing onto transparency leaves premultiplied colour.
        const SDL_BlendMode premultiplied = SDL_ComposeCustomBlendMode(
            SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD,
            SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
        if (SDL_SetTextureBlendMode(patch_, premultiplied) != 0) SDL_SetTextureBlendMode(patch_, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(patch_, SDL_ScaleModeLinear);
        patchSide_ = side;
    }
    const float above = ball.z + 1.2f * kR;
    // Shapes are bounded where they are drawn in the layers, so the ball is too.
    const float x = (c.x - offsetX_) / scale_, y = (c.y - offsetY_) / scale_, reach = r / scale_;
    const float scale = scale_, offsetX = offsetX_, offsetY = offsetY_;
    const SDL_FPoint corner{c.x - side / 4.f, c.y - side / 4.f};
    bool drawn = false;
    // The layer the ball passes under goes on top, as in the picture itself.
    for (int layer = 0; layer < 2; ++layer)
    for (const Shape& shape : scene_) {
        if (shape.item >= 0 || shape.flipper >= 0 || shape.aboveBall != (layer == 1) || !cached(game, shape)) continue;
        const SDL_FRect b = bounds(shape);
        if (b.x > x + reach || b.x + b.w < x - reach || b.y > y + reach || b.y + b.h < y - reach) continue;
        // Only the triangles by the ball, and of those the ones above it: a big
        // model is mostly elsewhere, and this is done every frame.
        Shape over = within(shape, {x - reach, y - reach, 2 * reach, 2 * reach});
        const auto height = [&](int i) { return over.heights.empty() ? over.height : over.heights[size_t(i)]; };
        size_t kept = 0;
        for (size_t i = 0; i + 2 < over.indices.size(); i += 3)
            if (height(over.indices[i]) + height(over.indices[i + 1]) + height(over.indices[i + 2]) > 3 * above)
                for (size_t k = 0; k < 3; ++k) over.indices[kept++] = over.indices[i + k];
        over.indices.resize(kept);
        if (over.indices.empty()) continue;
        const Drawn* d = shape.source < 0 ? nullptr : &drawn_[size_t(shape.source)];
        const uint32_t tint = d ? d->color : 0xffffff;
        for (SDL_Vertex& p : over.vertices) {
            p.color.r = Uint8(p.color.r * int(tint & 255) / 255 * dim / 255);
            p.color.g = Uint8(p.color.g * int((tint >> 8) & 255) / 255 * dim / 255);
            p.color.b = Uint8(p.color.b * int((tint >> 16) & 255) / 255 * dim / 255);
            if (d && d->opacity >= 0) p.color.a = Uint8(d->opacity * 255 / 8);
        }
        const bool swapped = d && d->image != lowered(table_.items[size_t(shape.source)].image);
        if (!drawn) {
            if (SDL_SetRenderTarget(renderer_, patch_) != 0) break;
            SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 0);
            SDL_RenderClear(renderer_);
            drawn = true;
        }
        scale_ = scale * 2;
        offsetX_ = (offsetX - corner.x) * 2;
        offsetY_ = (offsetY - corner.y) * 2;
        render(over, false, 0, {}, swapped ? &d->image : nullptr);
        scale_ = scale, offsetX_ = offsetX, offsetY_ = offsetY;
    }
    if (!drawn) return;
    SDL_SetRenderTarget(renderer_, screen::canvas());
    constexpr int kPoints = 24;
    std::vector<SDL_Vertex> disc;
    std::vector<int> fan;
    const auto put = [&](float dx, float dy) {
        disc.push_back({{c.x + dx, c.y + dy},
                        {255, 255, 255, 255},
                        {(c.x + dx - corner.x) * 2 / side, (c.y + dy - corner.y) * 2 / side}});
    };
    put(0, 0);
    for (int k = 0; k <= kPoints; ++k)
        put(r * std::cos(6.2831853f * float(k) / kPoints), r * std::sin(6.2831853f * float(k) / kPoints));
    for (int k = 1; k <= kPoints; ++k) fan.insert(fan.end(), {0, k, k + 1});
    SDL_RenderGeometry(renderer_, patch_, disc.data(), int(disc.size()), fan.data(), int(fan.size()));
}

// Draws a layer's artwork, or the part of it within a patch, onto the current
// target.
void View::paint(const Moment& game, int layer, const SDL_FRect* patch) {
    if (layer == 0) {  // the playfield itself lies under it all
        const float tw = std::max(1.f, table_.right - table_.left);
        const SDL_FRect floor{offsetX_, offsetY_ + kHeadroom * scale_, tw * scale_,
                              (tableHeight() - kHeadroom) * scale_};
        if (playfield_) {
            SDL_RenderCopyF(renderer_, playfield_, nullptr, &floor);
        } else {
            SDL_SetRenderDrawColor(renderer_, 30, 40, 50, 255);
            SDL_RenderFillRectF(renderer_, &floor);
        }
    }
    for (int pass = 0; pass < (layer == 2 ? 2 : 1); ++pass)
    for (const Shape& shape : scene_) {
        if (layer == 2 && shape.aboveBall != (pass == 1)) continue;
        if (shape.item >= 0 || shape.flipper >= 0 || (layer < 2 && shape.aboveBall != (layer == 1)) ||
            !cached(game, shape))
            continue;
        if (patch) {
            const SDL_FRect b = bounds(shape);
            if (b.x > patch->x + patch->w || b.x + b.w < patch->x || b.y > patch->y + patch->h || b.y + b.h < patch->y)
                continue;
        }
        Shape part;
        const Shape* draw = &shape;
        const Drawn* d = shape.source < 0 ? nullptr : &drawn_[size_t(shape.source)];
        const auto swing = shape.source < 0 ? swings_.end() : swings_.find(shape.source);
        if (swing != swings_.end() && swing->second != 0) part = swung(shape, swing->second), draw = &part;
        else if (patch) part = within(shape, *patch), draw = &part;
        if (layer == 2) {  // only what is higher than a ball on the playfield
            Shape high = *draw;
            const auto height = [&](int i) { return high.heights.empty() ? high.height : high.heights[size_t(i)]; };
            size_t kept = 0;
            for (size_t i = 0; i + 2 < high.indices.size(); i += 3)
                if (height(high.indices[i]) + height(high.indices[i + 1]) + height(high.indices[i + 2]) > 3 * kOverBall)
                    for (size_t k = 0; k < 3; ++k) high.indices[kept++] = high.indices[i + k];
            high.indices.resize(kept);
            part = std::move(high), draw = &part;
        }
        if (draw->indices.empty()) continue;
        const bool swapped = d && d->image != lowered(table_.items[size_t(shape.source)].image);
        if (d && d->opacity >= 0) {
            if (draw != &part) part = shape, draw = &part;
            for (SDL_Vertex& p : part.vertices) p.color.a = Uint8(d->opacity * 255 / 8);
        }
        if (d && d->color != 0xffffff) {
            if (draw != &part) part = shape, draw = &part;
            for (SDL_Vertex& p : part.vertices) {
                p.color.r = Uint8(p.color.r * (d->color & 255) / 255);
                p.color.g = Uint8(p.color.g * ((d->color >> 8) & 255) / 255);
                p.color.b = Uint8(p.color.b * ((d->color >> 16) & 255) / 255);
            }
        }
        render(*draw, false, 0, {}, swapped ? &d->image : nullptr);
        if (d && d->glow > 0) {  // lit from within: add its own picture again
            if (draw != &part) part = shape, draw = &part;
            for (SDL_Vertex& p : part.vertices) p.color.a = Uint8(d->glow * 255 / 8);
            SDL_Texture* picture = texture(part.image);
            SDL_BlendMode before = SDL_BLENDMODE_BLEND;
            if (picture) SDL_GetTextureBlendMode(picture, &before), SDL_SetTextureBlendMode(picture, SDL_BLENDMODE_ADD);
            else SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_ADD);
            render(*draw);
            if (picture) SDL_SetTextureBlendMode(picture, before);
            else SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
        }
    }
}

void View::repaint(const Moment& game) {
    if (stale_.empty()) return;
    // Patches that overlap are painted once, as one.
    std::vector<SDL_FRect> patches;
    for (SDL_FRect add : stale_) {
        for (size_t i = 0; i < patches.size();) {
            const SDL_FRect& p = patches[i];
            if (add.x > p.x + p.w || add.x + add.w < p.x || add.y > p.y + p.h || add.y + add.h < p.y) {
                ++i;
                continue;
            }
            const float right = std::max(add.x + add.w, p.x + p.w), bottom = std::max(add.y + add.h, p.y + p.h);
            add.x = std::min(add.x, p.x), add.y = std::min(add.y, p.y);
            add.w = right - add.x, add.h = bottom - add.y;
            patches.erase(patches.begin() + long(i));
            i = 0;
        }
        patches.push_back(add);
    }
    stale_.clear();
    const float scale = scale_, offsetX = offsetX_, offsetY = offsetY_;
    scale_ *= super_;
    offsetX_ = offsetY_ = 0;
    for (int i = 0; i < 3; ++i) {
        if (!layers_[i] || SDL_SetRenderTarget(renderer_, layers_[i]) != 0) continue;
        scale_ = scale * (i < 2 ? super_ : 1);
        for (const SDL_FRect& p : patches) {
            const int x = int(std::floor(p.x * scale_)) - 2, y = int(std::floor(p.y * scale_)) - 2;
            const SDL_Rect clip{x, y, int(std::ceil((p.x + p.w) * scale_)) + 2 - x,
                                int(std::ceil((p.y + p.h) * scale_)) + 2 - y};
            SDL_RenderSetClipRect(renderer_, &clip);
            SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
            SDL_SetRenderDrawColor(renderer_, 0, 0, 0, i == 0 ? 255 : 0);
            SDL_RenderFillRect(renderer_, &clip);
            SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
            paint(game, i, &p);
        }
        SDL_RenderSetClipRect(renderer_, nullptr);
    }
    occupy(game);
    SDL_SetRenderTarget(renderer_, screen::canvas());
    scale_ = scale;
    offsetX_ = offsetX;
    offsetY_ = offsetY;
}

// Marks the tiles of the layer above the ball that anything is drawn in. Much
// of it is bare, and blending bare picture costs a small graphics chip as much
// as blending artwork.
void View::occupy(const Moment& game) {
    used_.assign(size_t(kTilesAcross * kTilesDown), false);
    const float tw = std::max(1.f, table_.right - table_.left), th = tableHeight();
    for (const Shape& shape : scene_) {
        if (!shape.aboveBall || shape.item >= 0 || shape.flipper >= 0 || !cached(game, shape)) continue;
        const auto swing = shape.source < 0 ? swings_.end() : swings_.find(shape.source);
        const SDL_FRect b = bounds(swing != swings_.end() && swing->second != 0 ? swung(shape, swing->second) : shape);
        const auto tile = [](float at, float span, int count) {
            return std::clamp(int(at / span * float(count)), 0, count - 1);
        };
        for (int y = tile(b.y - 4, th, kTilesDown); y <= tile(b.y + b.h + 4, th, kTilesDown); ++y)
            for (int x = tile(b.x - 4, tw, kTilesAcross); x <= tile(b.x + b.w + 4, tw, kTilesAcross); ++x)
                used_[size_t(y * kTilesAcross + x)] = true;
    }
}

void View::copyAbove(const SDL_FRect& area) {
    int w = 0, h = 0;
    if (SDL_QueryTexture(layers_[1], nullptr, nullptr, &w, &h) != 0) return;
    for (int y = 0; y < kTilesDown; ++y)
        for (int x = 0; x < kTilesAcross; ++x) {
            if (!used_[size_t(y * kTilesAcross + x)]) continue;
            int end = x;  // a run of tiles is one copy
            while (end + 1 < kTilesAcross && used_[size_t(y * kTilesAcross + end + 1)]) ++end;
            const SDL_Rect from{w * x / kTilesAcross, h * y / kTilesDown, 0, 0};
            const SDL_Rect src{from.x, from.y, w * (end + 1) / kTilesAcross - from.x,
                               h * (y + 1) / kTilesDown - from.y};
            const SDL_FRect to{area.x + area.w * float(src.x) / float(w), area.y + area.h * float(src.y) / float(h),
                               area.w * float(src.w) / float(w), area.h * float(src.h) / float(h)};
            SDL_RenderCopyF(renderer_, layers_[1], &src, &to);
            x = end;
        }
}

// Things the script shows and hides are left out of the cache and drawn live.
// The fixed artwork is drawn once per window size; each frame only copies it.
void View::cacheLayers(const Moment& game, int width, int height) {
    if (width == layerWidth_ && height == layerHeight_) return;
    layerWidth_ = width;
    layerHeight_ = height;
    // Drawing large and scaling down smooths every edge, at no cost per frame.
    SDL_RendererInfo info{};
    SDL_GetRendererInfo(renderer_, &info);
    const int limit = info.max_texture_width > 0 ? std::min(info.max_texture_width, info.max_texture_height) : 4096;
    const float super = std::min({2.f, float(limit) / width, float(limit) / height,
                                  std::sqrt(kCachedPixels / (float(width) * float(height)))});
    super_ = super;
    const float scale = scale_, offsetX = offsetX_, offsetY = offsetY_;
    scale_ *= super;
    offsetX_ = offsetY_ = 0;
    // Drawing onto transparency leaves premultiplied colour, so composite accordingly.
    const SDL_BlendMode premultiplied = SDL_ComposeCustomBlendMode(
        SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD,
        SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
    for (int i = 0; i < 3; ++i) {
        const float larger = i < 2 ? super : 1;  // the ball's patch needs no smoothing
        scale_ = scale * larger;
        if (layers_[i]) SDL_DestroyTexture(layers_[i]);
        layers_[i] = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET,
                                       int(width * larger), int(height * larger));
        if (!layers_[i] || SDL_SetRenderTarget(renderer_, layers_[i]) != 0) {
            SDL_Log("cannot cache artwork: %s", SDL_GetError());
            continue;
        }
        // The first is solid, and simply copied.
        if (i == 0) SDL_SetTextureBlendMode(layers_[i], SDL_BLENDMODE_NONE);
        else if (SDL_SetTextureBlendMode(layers_[i], premultiplied) != 0)
            SDL_SetTextureBlendMode(layers_[i], SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(layers_[i], SDL_ScaleModeLinear);
        SDL_SetRenderDrawColor(renderer_, 0, 0, 0, i == 0 ? 255 : 0);
        SDL_RenderClear(renderer_);
        SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);  // used by plain-colour shapes
        paint(game, i, nullptr);
    }
    stale_.clear();
    occupy(game);
    SDL_SetRenderTarget(renderer_, screen::canvas());
    scale_ = scale;
    offsetX_ = offsetX;
    offsetY_ = offsetY;
}

SDL_FPoint View::map(Vec2 v, float height) const {
    return {offsetX_ + (v.x - table_.left) * scale_,
            offsetY_ + ((v.y - table_.top) * kTilt + kHeadroom - height * kLift) * scale_};
}

void View::lines(const std::vector<Vec2>& v) {
    Uint8 r, g, b, a;
    SDL_GetRenderDrawColor(renderer_, &r, &g, &b, &a);
    for (size_t i = 0; i + 1 < v.size(); ++i) {
        const float dx = v[i + 1].x - v[i].x, dy = v[i + 1].y - v[i].y;
        const float len = std::hypot(dx, dy);
        if (len <= 0) continue;
        const float nx = -dy / len * 0.5f / scale_, ny = dx / len * 0.5f / scale_;  // one pixel wide
        quad({v[i].x + nx, v[i].y + ny}, {v[i + 1].x + nx, v[i + 1].y + ny},
             {v[i + 1].x - nx, v[i + 1].y - ny}, {v[i].x - nx, v[i].y - ny}, {r, g, b, a});
    }
}

void View::circle(Vec2 c, float r) {
    std::vector<Vec2> v;
    for (int i = 0; i <= 24; ++i) v.push_back(polar(c, i * 15.f, r));
    lines(v);
}

void View::item(const Item& it) {
    auto color = [&](Uint8 r, Uint8 g, Uint8 b) { SDL_SetRenderDrawColor(renderer_, r, g, b, 255); };
    switch (it.type) {
        case ItemType::Wall: color(230, 230, 230); lines(spline(it.points, true)); break;
        case ItemType::Rubber: color(255, 90, 90); lines(spline(it.points, true)); break;
        case ItemType::Ramp: {
            color(80, 200, 255);
            const auto path = spline(it.points, false);
            std::vector<Vec2> a, b;
            for (size_t i = 0; i < path.size(); ++i) {
                const Vec2 prev = path[i ? i - 1 : 0], next = path[std::min(i + 1, path.size() - 1)];
                const float dx = next.x - prev.x, dy = next.y - prev.y;
                const float len = std::max(std::hypot(dx, dy), 1e-3f);
                const float t = float(i) / float(path.size() - 1);
                const float half = (it.width + (it.widthEnd - it.width) * t) / 2;
                a.push_back({path[i].x - dy / len * half, path[i].y + dx / len * half});
                b.push_back({path[i].x + dy / len * half, path[i].y - dx / len * half});
            }
            lines(a);
            lines(b);
            break;
        }
        case ItemType::Bumper: color(255, 140, 0); circle(it.center, it.radius); break;
        case ItemType::Kicker: color(200, 100, 255); circle(it.center, it.radius); break;
        case ItemType::Trigger: color(90, 255, 120); circle(it.center, it.radius); break;
        case ItemType::Gate:
        case ItemType::Spinner:
            color(160, 160, 255);
            lines({polar(it.center, it.rotation + 90, it.length / 2),
                   polar(it.center, it.rotation - 90, it.length / 2)});
            break;
        case ItemType::HitTarget:
            color(255, 0, 200);
            lines({polar(it.center, it.rotation + 90, it.width / 2),
                   polar(it.center, it.rotation - 90, it.width / 2)});
            break;
        default: break;  // 3D meshes, flashers, text, timers: nothing to outline
    }
}

void View::fill(const std::vector<Vec2>& convex, SDL_Color color) {
    std::vector<SDL_Vertex> v;
    for (const Vec2& p : convex) v.push_back({map(p), color, {0, 0}});
    std::vector<int> index;
    for (int i = 1; i + 1 < int(v.size()); ++i) index.insert(index.end(), {0, i, i + 1});
    if (index.empty()) return;
    submit(nullptr, v.data(), int(v.size()), index.data(), int(index.size()));
    const int n = int(v.size());
    std::vector<std::array<int, 3>> sides;  // of a fan: each with a corner inside of it
    for (int i = 0; i < n; ++i) sides.push_back({i, (i + 1) % n, i == 0 ? 2 : i == n - 1 ? n - 2 : 0});
    feather(v, sides, nullptr);
}

void View::disc(Vec2 c, float r, SDL_Color color) {
    std::vector<Vec2> v;
    for (int i = 0; i < 24; ++i) v.push_back(polar(c, i * 15.f, r));
    fill(v, color);
}

void View::quad(Vec2 a, Vec2 b, Vec2 c, Vec2 d, SDL_Color color) { fill({a, b, c, d}, color); }

namespace {
constexpr int kSkin = 128;                          // pixels across the ball's picture
constexpr int kAroundWide = 24, kAroundTall = 48;   // and of the playfield's colours
}  // namespace

// Draws a chrome sphere once, seen from above, and shrinks the playfield to a
// few blocks of colour for it to mirror.
void View::makeChrome() {
    std::vector<uint32_t> pixels(size_t(kSkin * kSkin), 0);
    const auto step = [](float a, float b, float x) {
        const float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
        return t * t * (3 - 2 * t);
    };
    // What a steel ball shows in a lit room: silver all round, hard-edged dark
    // shapes across the middle and bright streaks between them. In unit circle.
    static const std::vector<std::vector<Vec2>> kDark = {
        {{0.08f, -0.92f}, {0.37f, -0.84f}, {0.64f, -0.66f}, {0.78f, -0.42f}, {0.82f, -0.18f}, {0.73f, 0.07f},
         {0.65f, 0.14f}, {0.55f, -0.06f}, {0.40f, -0.22f}, {0.20f, -0.44f}, {0.07f, -0.68f}},
        {{-0.77f, -0.21f}, {-0.61f, -0.36f}, {-0.43f, -0.45f}, {-0.31f, -0.36f}, {-0.23f, -0.18f},
         {-0.31f, -0.11f}, {-0.41f, 0.10f}, {-0.46f, 0.22f}, {-0.61f, 0.13f}, {-0.75f, -0.08f}},
        {{-0.25f, -0.10f}, {-0.12f, -0.27f}, {0.05f, -0.31f}, {0.21f, -0.27f}, {0.37f, -0.05f},
         {0.50f, 0.24f}, {0.37f, 0.36f}, {0.06f, 0.39f}, {-0.17f, 0.37f}, {-0.37f, 0.30f}}};
    static const std::array<std::pair<Vec2, Vec2>, 3> kStreaks = {
        {{{-0.39f, 0.18f}, {-0.24f, -0.10f}}, {{0.27f, -0.28f}, {0.57f, 0.16f}}, {{-0.13f, -0.31f}, {0.03f, -0.39f}}}};
    const auto away = [](Vec2 p, Vec2 a, Vec2 b) {  // distance to a segment
        const float dx = b.x - a.x, dy = b.y - a.y;
        const float t = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / (dx * dx + dy * dy), 0.f, 1.f);
        return std::hypot(p.x - a.x - dx * t, p.y - a.y - dy * t);
    };
    for (int py = 0; py < kSkin; ++py)
        for (int px = 0; px < kSkin; ++px) {
            const float x = (float(px) + 0.5f) / kSkin * 2 - 1, y = (float(py) + 0.5f) / kSkin * 2 - 1;
            const Vec2 p{x, y};
            const float out = std::hypot(x, y);
            // Silver, whitest at the upper left and greyer below.
            float shade = 0.66f + 0.3f * step(0.3f, -0.9f, y + 0.6f * x) - 0.1f * step(0.3f, 1.f, y);
            shade *= 1 - 0.3f * step(0.88f, 1.f, out);
            for (const auto& shape : kDark) {
                bool inside = false;
                float edge = 9;
                for (size_t i = 0, j = shape.size() - 1; i < shape.size(); j = i++) {
                    const Vec2 a = shape[i], b = shape[j];
                    if ((a.y > y) != (b.y > y) && x < a.x + (b.x - a.x) * (y - a.y) / (b.y - a.y))
                        inside = !inside;
                    edge = std::min(edge, away(p, a, b));
                }
                const float dark = step(-0.07f, 0.07f, inside ? edge : -edge);
                shade += (0.1f + 0.2f * step(-0.3f, -0.8f, y) + 0.08f * step(0.1f, 0.4f, y) - shade) * dark;
            }
            for (const auto& [a, b] : kStreaks)
                shade += (1.f - shade) * step(0.11f, 0.02f, away(p, a, b));
            const auto channel = [&](float tint) {
                return uint32_t(std::clamp(shade * tint * 255, 0.f, 255.f));
            };
            pixels[size_t(py * kSkin + px)] = 0xff000000u | channel(0.99f) << 16 | channel(1.0f) << 8 | channel(1.03f);
        }
    chrome_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, kSkin, kSkin);
    if (chrome_) {
        SDL_UpdateTexture(chrome_, nullptr, pixels.data(), kSkin * 4);
        SDL_SetTextureBlendMode(chrome_, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(chrome_, SDL_ScaleModeLinear);
    }

    if (table_.playfield.empty()) return;
    SDL_Surface* raw = IMG_Load_RW(SDL_RWFromConstMem(table_.playfield.data(), int(table_.playfield.size())), 1);
    if (!raw) return;
    SDL_Surface* rgba = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_ARGB8888, 0);
    SDL_FreeSurface(raw);
    if (!rgba) return;
    std::vector<std::array<uint32_t, 4>> sums(size_t(kAroundWide * kAroundTall), {0, 0, 0, 0});
    for (int y = 0; y < rgba->h; y += 4) {
        const uint32_t* row = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(rgba->pixels) + y * rgba->pitch);
        for (int x = 0; x < rgba->w; x += 4) {
            auto& sum = sums[size_t(y * kAroundTall / rgba->h * kAroundWide + x * kAroundWide / rgba->w)];
            sum[0] += (row[x] >> 16) & 255, sum[1] += (row[x] >> 8) & 255, sum[2] += row[x] & 255, ++sum[3];
        }
    }
    SDL_FreeSurface(rgba);
    for (const auto& sum : sums) {
        const uint32_t n = std::max(1u, sum[3]);
        surroundings_.push_back({Uint8(sum[0] / n), Uint8(sum[1] / n), Uint8(sum[2] / n), 255});
    }
}

SDL_Color View::around(Vec2 at) const {
    if (surroundings_.empty()) return {120, 100, 80, 255};
    const float u = std::clamp((at.x - table_.left) / (table_.right - table_.left) * kAroundWide - 0.5f, 0.f,
                               float(kAroundWide - 1));
    const float v = std::clamp((at.y - table_.top) / (table_.bottom - table_.top) * kAroundTall - 0.5f, 0.f,
                               float(kAroundTall - 1));
    const int x = std::min(int(u), kAroundWide - 2), y = std::min(int(v), kAroundTall - 2);
    const float fx = u - float(x), fy = v - float(y);
    const auto mix = [&](auto channel) {
        const auto at_ = [&](int i, int j) { return float(channel(surroundings_[size_t(j * kAroundWide + i)])); };
        const float top = at_(x, y) + (at_(x + 1, y) - at_(x, y)) * fx;
        const float bottom = at_(x, y + 1) + (at_(x + 1, y + 1) - at_(x, y + 1)) * fx;
        const float mean = top + (bottom - top) * fy;
        return Uint8(mean);
    };
    return {mix([](SDL_Color c) { return c.r; }), mix([](SDL_Color c) { return c.g; }),
            mix([](SDL_Color c) { return c.b; }), 255};
}

void View::chrome(const Ball& ball, Uint8 alpha) {
    constexpr int kPoints = 32;
    constexpr float kRadius = Physics::kBallRadius;
    const auto at = [&](float x, float y) { return map({ball.pos.x + x * kRadius, ball.pos.y + y * kRadius}); };

    std::vector<SDL_Vertex> skin{{at(0, 0), {255, 255, 255, alpha}, {0.5f, 0.5f}}};
    std::vector<int> fan;
    for (int i = 0; i < kPoints; ++i) {
        const float a = 6.2831853f * float(i) / kPoints, x = std::cos(a), y = std::sin(a);
        skin.push_back({at(x, y), {255, 255, 255, alpha}, {0.5f + x * 0.49f, 0.5f + y * 0.49f}});
        fan.insert(fan.end(), {0, 1 + i, 1 + (i + 1) % kPoints});
    }
    SDL_RenderGeometry(renderer_, chrome_, skin.data(), int(skin.size()), fan.data(), int(fan.size()));
    std::vector<std::array<int, 3>> round;
    for (int i = 0; i < kPoints; ++i) round.push_back({1 + i, 1 + (i + 1) % kPoints, 0});
    feather(skin, round, chrome_);

    // The playfield in the mirror: nothing in the middle, strongest at the rim
    // and on the side nearest the player.
    std::vector<SDL_Vertex> glow;
    std::vector<int> bands;
    for (const float ring : {0.35f, 0.72f, 0.97f}) {
        const int first = int(glow.size());
        for (int i = 0; i < kPoints; ++i) {
            const float a = 6.2831853f * float(i) / kPoints, x = std::cos(a), y = std::sin(a);
            SDL_Color c = around({ball.pos.x + x * 110, ball.pos.y + y * 110});
            const float low = std::clamp(0.45f + 0.75f * y, 0.12f, 1.f);  // mostly from below
            const float strength = ring < 0.5f ? 0.f : (ring < 0.9f ? 0.22f : 0.34f) * low;
            c.a = Uint8(float(alpha) * strength);
            glow.push_back({at(x * ring, y * ring), c, {0, 0}});
        }
        if (first)
            for (int i = 0; i < kPoints; ++i) {
                const int a = first - kPoints + i, b = first - kPoints + (i + 1) % kPoints;
                bands.insert(bands.end(), {a, first + i, first + (i + 1) % kPoints, a, first + (i + 1) % kPoints, b});
            }
    }
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(renderer_, nullptr, glow.data(), int(glow.size()), bands.data(), int(bands.size()));

    // Faint scuffs that turn with the ball, so that its spin shows.
    static constexpr float kScuffs[][4] = {  // where on the ball, and how wide
        {0.80f, 0.00f, 0.60f, 0.17f},   {-0.48f, 0.64f, 0.60f, 0.12f},  {-0.36f, -0.48f, 0.80f, 0.09f},
        {-0.80f, 0.00f, -0.60f, 0.17f}, {0.48f, -0.64f, -0.60f, 0.12f}, {0.36f, 0.48f, -0.80f, 0.09f},
        {0.00f, 0.96f, -0.28f, 0.14f},  {0.00f, -0.96f, 0.28f, 0.14f}};
    for (const auto& scuff : kScuffs) {
        float p[3] = {0, 0, 0};
        for (int axis = 0; axis < 3; ++axis)
            for (int k = 0; k < 3; ++k) p[k] += scuff[axis] * ball.turned[axis][k];
        if (p[2] <= 0.15f) continue;  // round the far side
        disc({ball.pos.x + p[0] * kRadius * 0.85f, ball.pos.y + p[1] * kRadius * 0.85f}, kRadius * scuff[3] * p[2],
             {120, 120, 130, Uint8(float(alpha) * 0.3f * p[2])});
    }
}

// A round metal bar: dark at the edges, with a bright line left of the middle.
void View::rod(float x, float top, float bottom, float half, SDL_Color base) {
    constexpr float kEdges[] = {-1, -0.7f, -0.45f, -0.15f, 0.35f, 0.7f, 1};
    constexpr float kShades[] = {0.4f, 0.85f, 1.45f, 1.0f, 0.65f, 0.35f};
    for (int i = 0; i < 6; ++i) {
        const auto lit = [&](Uint8 c) { return Uint8(std::min(255.f, float(c) * kShades[i])); };
        const float a = x + kEdges[i] * half, b = x + kEdges[i + 1] * half;
        quad({a, top}, {b, top}, {b, bottom}, {a, bottom}, {lit(base.r), lit(base.g), lit(base.b), base.a});
    }
}

// Rubber tip, collar, rod in its spring, and the knob the player pulls.
void View::drawPlunger(const Moment::Stage& physics, Uint8 alpha, float held) {
    const Vec2 c = physics.plungerDrawn(held);
    const float half = std::clamp(physics.plungerWidth() / 2, 14.f, 24.f);
    const SDL_Color rubber{70, 62, 66, alpha}, chrome{175, 180, 195, alpha}, brass{205, 160, 70, alpha};
    height_ = 25;
    const float collar = c.y + 22;
    // The knob stays inside the table, and follows the rod when it is pulled.
    const float knob = std::max(collar + 40, std::min(table_.bottom - half - 4, c.y + 150));
    rod(c.x, collar, knob, half * 0.3f, chrome);
    // The spring sits against the cabinet, so pulling the rod squeezes it.
    const float wall = std::max(collar + 16, std::min(knob - 14, table_.bottom - 60));
    constexpr int kCoils = 7;
    const float pitch = (wall - collar - 8) / kCoils;
    for (int i = 0; i < kCoils; ++i) {
        const float y = collar + 8 + pitch * float(i), w = half * 0.75f;
        quad({c.x - w, y + pitch * 0.55f}, {c.x + w, y}, {c.x + w, y + std::min(5.f, pitch * 0.5f)},
             {c.x - w, y + pitch * 0.55f + std::min(5.f, pitch * 0.5f)}, {150, 154, 168, alpha});
    }
    rod(c.x, wall, wall + 7, half * 0.9f, brass);
    rod(c.x, collar, collar + 8, half * 0.85f, chrome);
    rod(c.x, c.y + 7, collar, half * 0.55f, chrome);
    rod(c.x, c.y, c.y + 10, half, rubber);
    quad({c.x - half * 0.7f, c.y + 1}, {c.x + half * 0.7f, c.y + 1}, {c.x + half * 0.7f, c.y + 3},
         {c.x - half * 0.7f, c.y + 3}, {130, 118, 124, alpha});
    disc({c.x, knob}, half, {95, 20, 24, alpha});
    disc({c.x, knob}, half * 0.82f, {190, 40, 40, alpha});
    disc({c.x - half * 0.25f, knob - half * 0.25f}, half * 0.45f, {232, 100, 90, alpha});
    disc({c.x - half * 0.35f, knob - half * 0.35f}, half * 0.16f, {255, 215, 205, alpha});
    height_ = 0;
}

// A pool of light: full in the middle, fading to nothing at the rim.
// Adds a soft patch of light to those waiting to be drawn: all of them go to
// the graphics chip at once, which costs a fraction of one at a time.
void View::radial(Vec2 centre, const std::vector<Vec2>& rim, SDL_Color inner, SDL_Color outer) {
    const int kRings = coarse_ ? 2 : 4;  // steps of the fade
    const int n = int(rim.size());
    if (n < 3) return;
    const int first = int(patches_.size());
    patches_.push_back({map(centre), inner, {0, 0}});
    for (int ring = 1; ring <= kRings; ++ring) {
        const float t = float(ring) / kRings, k = (1 - t) * (1 + t * 0.5f);
        const auto mix = [t](Uint8 a, Uint8 b) { return Uint8(float(a) + (float(b) - float(a)) * t); };
        const SDL_Color c{mix(inner.r, outer.r), mix(inner.g, outer.g), mix(inner.b, outer.b), Uint8(inner.a * k)};
        for (const Vec2& p : rim)
            patches_.push_back({map({centre.x + (p.x - centre.x) * t, centre.y + (p.y - centre.y) * t}), c, {0, 0}});
    }
    for (int i = 0; i < n; ++i)
        for (const int at : {0, 1 + i, 1 + (i + 1) % n}) patchIndices_.push_back(first + at);
    for (int ring = 1; ring < kRings; ++ring)
        for (int i = 0; i < n; ++i) {
            const int in = 1 + (ring - 1) * n + i, next = 1 + (ring - 1) * n + (i + 1) % n;
            for (const int at : {in, in + n, next + n, in, next + n, next}) patchIndices_.push_back(first + at);
        }
}

// The rim of a round patch of light.
std::vector<Vec2> View::round(Vec2 c, float r) const {
    const int points = coarse_ ? 12 : 20;
    std::vector<Vec2> rim;
    for (int i = 0; i < points; ++i) {
        const float a = 6.2831853f * float(i) / float(points);
        rim.push_back({c.x + r * std::cos(a), c.y + r * std::sin(a)});
    }
    return rim;
}

// Drops the points of an outline that hardly bend it: a spline gives many more
// than the glow of a small lamp can show.
void View::thin(std::vector<Vec2>& outline) {
    constexpr float kBend = 1.5f;  // table units
    std::vector<Vec2> kept;
    for (size_t i = 0; i < outline.size(); ++i) {
        const Vec2 a = kept.empty() ? outline.back() : kept.back(), p = outline[i], b = outline[(i + 1) % outline.size()];
        const float x = b.x - a.x, y = b.y - a.y, length = std::hypot(x, y);
        const float off = length > 0 ? std::fabs((p.x - a.x) * y - (p.y - a.y) * x) / length : std::hypot(p.x - a.x, p.y - a.y);
        if (off >= kBend || std::hypot(p.x - a.x, p.y - a.y) > 25) kept.push_back(p);
    }
    if (kept.size() >= 3) outline = std::move(kept);
}

void View::drawPatches() {
    if (!patchIndices_.empty())
        SDL_RenderGeometry(renderer_, nullptr, patches_.data(), int(patches_.size()), patchIndices_.data(),
                           int(patchIndices_.size()));
    patches_.clear();
    patchIndices_.clear();
}

namespace {
SDL_Color lampColor(uint32_t c, float alpha) {
    return {Uint8(c), Uint8(c >> 8), Uint8(c >> 16), Uint8(std::clamp(alpha, 0.f, 255.f))};
}
}  // namespace

// The room is dim. A light map, brighter around every lit lamp, multiplies the
// picture, and the lamps themselves then get a glow added on top. The map is
// made before anything goes to the screen: to leave the screen for a texture
// half way through a frame costs a small graphics chip dear. It is kept while
// no lamp changes.
void View::makeLight(const Moment& game, const SDL_FRect& area) {
    constexpr int kShrink = 4;  // the light map is soft, so it can be small
    const int w = std::max(1, int(area.w) / kShrink), h = std::max(1, int(area.h) / kShrink);
    if (!lightMap_ || w != lightWidth_ || h != lightHeight_) {
        SDL_DestroyTexture(lightMap_);
        lightMap_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
        lamps_.clear();
        if (!lightMap_) return;
        SDL_SetTextureBlendMode(lightMap_, SDL_BLENDMODE_MOD);
        lightWidth_ = w;
        lightHeight_ = h;
    }
    std::vector<int> lit;
    for (int i = 0; i < int(table_.items.size()); ++i)
        if (table_.items[size_t(i)].type == ItemType::Light && game.lit(i)) lit.push_back(i);

    // All that the map depends on.
    std::vector<uint32_t> now{uint32_t(std::lround(scale_ * 4096))};
    for (const int i : lit) {
        const Vec2 moved = game.shift(i);
        for (const uint32_t v : {uint32_t(i), game.lampColor(i, true), game.lampColor(i, false),
                                 uint32_t(std::lround(game.brightness(i) * 32)),
                                 uint32_t(std::lround(moved.x)), uint32_t(std::lround(moved.y))})
            now.push_back(v);
    }
    if (now == lamps_) return;
    // On a small machine at most every other frame: the eye does not tell.
    if (!lamps_.empty() && logfile::total() < 1536 && (++lightTurn_ & 1)) return;
    lamps_ = std::move(now);

    const auto circle = [this](Vec2 c, float r) { return round(c, r); };

    const float scale = scale_, x = offsetX_, y = offsetY_;
    scale_ = scale / kShrink;
    offsetX_ = offsetY_ = 0;
    SDL_SetRenderTarget(renderer_, lightMap_);
    if (baked_) SDL_SetRenderDrawColor(renderer_, 235, 232, 245, 255);  // dark enough already
    else SDL_SetRenderDrawColor(renderer_, 188, 186, 198, 255);
    SDL_RenderClear(renderer_);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_ADD);
    for (const int i : lit) {
        const Item* it = &table_.items[size_t(i)];
        const uint32_t full = game.lampColor(i, true), edge = game.lampColor(i, false);
        // Baked tables use many large helper lamps; keep their light close.
        const float reach = baked_ ? std::clamp(it->radius * 0.5f, 25.f, 45.f) : std::max(it->radius, 40.f);
        const float strength = 255 * std::clamp(it->intensity / 12, 0.35f, 0.9f) * (baked_ ? 0.5f : 1.f) *
                               game.brightness(i);
        const Vec2 moved = game.shift(i), at{it->center.x + moved.x, it->center.y + moved.y};
        radial(at, circle(at, reach), lampColor(full, strength), lampColor(edge, strength));
    }
    drawPatches();
    SDL_SetRenderTarget(renderer_, screen::canvas());
    scale_ = scale;
    offsetX_ = x;
    offsetY_ = y;
}

// Whether a lamp sits up on a plastic or a raised playfield, over the covers.
bool View::raised(const Item& it) const {
    if (it.surface.empty()) return false;
    return std::any_of(table_.items.begin(), table_.items.end(), [&](const Item& other) {
        return other.type == ItemType::Wall && other.name == it.surface && other.heightTop >= 2 * Physics::kBallRadius;
    });
}

// The glow of the lit lamps: those at playfield height before the covers are
// drawn, so that they are hidden by them, and the raised ones after.
void View::glows(const Moment& game, bool high) {
    const auto circle = [this](Vec2 c, float r) { return round(c, r); };
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_ADD);
    std::vector<Vec2> glowing;
    for (int i = 0; i < int(table_.items.size()); ++i) {
        const Item* it = &table_.items[size_t(i)];
        if (it->type != ItemType::Light || !game.lit(i) || raised_[size_t(i)] != high) continue;
        const uint32_t full = game.lampColor(i, true), edge = game.lampColor(i, false);
        const Vec2 moved = game.shift(i), at{it->center.x + moved.x, it->center.y + moved.y};
        // Tables stack several lamps on one spot; glows added up would burn it white.
        if (std::any_of(glowing.begin(), glowing.end(), [&](Vec2 c) {
                return std::hypot(c.x - at.x, c.y - at.y) < 15;
            }))
            continue;
        glowing.push_back(at);
        // The lamp's own shape, such as an arrow or a circle set in the playfield.
        std::vector<Vec2>& outline = outlines_[i];
        if (outline.empty()) {
            outline = spline(it->points, true);
            if (outline.size() > 3) outline.pop_back();
            if (coarse_) thin(outline);
        }
        std::vector<Vec2> shape = outline;
        for (Vec2& p : shape) p = {p.x + moved.x, p.y + moved.y};
        float size = 1;
        for (const Vec2& p : shape) size = std::max(size, std::hypot(p.x - at.x, p.y - at.y));
        const float level = game.brightness(i);
        // Large outlines only say where the light falls, which the light map
        // covers already; drawn themselves they would show as streaks.
        // Baked inserts are drawn dark, so a lit one is filled with its colour.
        if (baked_ && size < 90) radial(at, shape, lampColor(edge, 255 * level), lampColor(edge, 230 * level));
        else if (baked_) radial(at, circle(at, 14), lampColor(edge, 90 * level), lampColor(edge, 90 * level));
        else if (size < 90) radial(at, shape, lampColor(full, 130 * level), lampColor(edge, 140 * level));
        if (it->bulb && !baked_) radial(at, circle(at, 30), lampColor(edge, 45 * level), lampColor(edge, 45 * level));
    }
    drawPatches();
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
}

// A struck pop bumper shakes: its own picture, copied from the layers it is
// drawn in, jumps about for a moment.
void View::shake(const Moment& game, const SDL_FRect& area) {
    constexpr int kPoints = 24;
    for (int i = 0; i < int(table_.items.size()); ++i) {
        const Item& it = table_.items[size_t(i)];
        if (it.type != ItemType::Bumper) continue;
        const float left = game.struck(i);
        if (left <= 0) continue;
        const float by = std::sin(left * 18.85f) * left * 9 * scale_;  // three quick swings
        const SDL_FPoint c = map(it.center, 45);
        const float r = it.radius * 1.3f * scale_;
        std::vector<SDL_Vertex> disc;
        std::vector<int> fan;
        const auto put = [&](float dx, float dy) {
            disc.push_back({{c.x + dx * 1.04f + by, c.y + dy * 1.04f - by * 0.5f},
                            {255, 255, 255, 255},
                            {(c.x + dx - area.x) / area.w, (c.y + dy - area.y) / area.h}});
        };
        put(0, 0);
        for (int k = 0; k <= kPoints; ++k) {
            const float a = 6.2831853f * float(k) / kPoints;
            put(r * std::cos(a), r * std::sin(a));
        }
        for (int k = 1; k <= kPoints; ++k) fan.insert(fan.end(), {0, k, k + 1});
        if (layers_[2])  // the raised parts alone: the first layer is solid
            SDL_RenderGeometry(renderer_, layers_[2], disc.data(), int(disc.size()), fan.data(), int(fan.size()));
    }
}

float View::barHeight(int height) const {
    return std::max(32.f, height / (screenShown_ == 2 ? 6.f : matrix_ || screenShown_ ? 9.f : 22.f));
}

// The dot matrix display, in the orange of the real ones.
void View::dotMatrix(float width, float height) {
    rom::display(dots_, dotsWide_, dotsHigh_, dotsFrame_);
    if (dots_.empty()) return;
    // Whole pixels to a dot, so that every dot and every gap comes out the same.
    float dot = std::min(width / float(dotsWide_), height / float(dotsHigh_));
    if (dot >= 1) dot = std::floor(dot);
    const float left = std::floor((width - dot * float(dotsWide_)) / 2), top = std::floor((height - dot * float(dotsHigh_)) / 2);
    const float size = dot >= 3 ? dot - 1 : dot;  // the gap between dots, where there is room
    std::map<int, std::vector<SDL_FRect>> levels;
    for (int y = 0; y < dotsHigh_; ++y)
        for (int x = 0; x < dotsWide_; ++x)
            levels[dots_[size_t(y) * size_t(dotsWide_) + size_t(x)]].push_back(
                {left + float(x) * dot, top + float(y) * dot, size, size});
    for (const auto& [level, rects] : levels) {
        SDL_SetRenderDrawColor(renderer_, Uint8(40 + 215 * level / 255), Uint8(20 + 140 * level / 255),
                               Uint8(8 + 30 * level / 255), 255);
        SDL_RenderFillRectsF(renderer_, rects.data(), int(rects.size()));
    }
}

float View::tableHeight() const { return std::max(1.f, table_.bottom - table_.top) * kTilt + kHeadroom; }

float View::wholeWidth(int height) const {
    const float bar = beside_ ? 0 : barHeight(height);
    return std::max(1.f, table_.right - table_.left) * (height - bar) / tableHeight();
}

float View::panelWidth(int height) const {
    const float table = wholeWidth(height);
    const float bar = beside_ ? 0 : barHeight(height);
    const float art = panel_ ? std::min(table, (height - bar) * panel_->aspect()) : 0;
    return std::floor(beside_ ? std::max(art, table * 0.8f) : art);
}

// Moves the camera towards the ball furthest down the table, the one that needs
// attention. The height is kept in drawn units, the width in table units.
void View::follow(const Moment::Stage& physics, float seen) {
    const auto down = [&](Vec2 at) { return (at.y - table_.top) * kTilt + kHeadroom; };
    const Vec2 lane = physics.hasLane() ? physics.lane() : Vec2{table_.right, table_.bottom};
    const Ball* target = nullptr;
    float lowest = 0;
    bool loose = false;  // whether the target is in nothing's grip
    for (const Ball& ball : physics.balls()) {
        if (ball.heldBy >= 0) {
            const std::string name = lowered(table_.items[size_t(ball.heldBy)].name);
            if (name.find("trough") != std::string::npos || name.find("drain") != std::string::npos) continue;
        }
        // One waiting at the plunger matters only if there is no other.
        const bool waiting = std::fabs(ball.pos.x - lane.x) < 60 && ball.pos.y > table_.bottom * 0.75f;
        const float rank = waiting ? ball.pos.y - table_.bottom * 2 : ball.pos.y;
        // A held ball matters only if none is loose: a table may keep its
        // spares in holes of any name at the bottom.
        const bool isLoose = ball.heldBy < 0;
        if (!target || (isLoose && !loose) || (isLoose == loose && rank > lowest))
            target = &ball, lowest = rank, loose = isLoose;
    }
    // With no ball in sight, show the flippers.
    // The ball rides a third of the way down the view, leaving the rest to show
    // where it is falling to.
    constexpr float kBallAt = 1.f / 3;
    const float below = seen * (0.5f - kBallAt);  // from the ball to the centre
    Vec2 aim{(table_.left + table_.right) / 2, tableHeight()};
    // Easing trails a moving point by its speed over the rate, so aim that far
    // ahead of a falling ball to keep it in place on screen.
    constexpr float kRate = 8;
    if (target) aim = {target->pos.x, down(target->pos) + below + std::max(0.f, target->vel.y) * kTilt / kRate};

    const Uint64 now = SDL_GetPerformanceCounter();
    const float elapsed = float(now - followedAt_) / float(SDL_GetPerformanceFrequency());
    followedAt_ = now;
    if (!placed_) {
        camera_ = aim;
        placed_ = true;
        return;
    }
    const float ease = 1 - std::exp(-kRate * std::min(elapsed, 0.1f));
    camera_.x += (aim.x - camera_.x) * ease;
    camera_.y += (aim.y - camera_.y) * ease;
    // However fast, the ball never gets near the edge of the view.
    // Whatever it does, the ball stays between the middle of the view and a
    // sixth of the way down.
    if (target) camera_.y = std::clamp(camera_.y, down(target->pos), down(target->pos) + 2 * below);
    if (tableHeight() > seen) camera_.y = std::clamp(camera_.y, seen / 2, tableHeight() - seen / 2);
}

void View::draw(Game& game, bool outlines) {
    moment_.capture(game, table_);
    draw(moment_, outlines);
}

void View::draw(const Moment& game, bool outlines) {
    const Moment::Stage& physics = game.physics();
    int w = 0, h = 0;
    screen::size(renderer_, &w, &h);
    // Drawn first, as that is done in a texture of its own.
    const FlexScreen* const flex = game.screen();
    screenShown_ = !flex ? 0 : flex->stage.children.empty() ? 1 : 2;
    if (flex && !dmd_) dmd_ = std::make_unique<DmdView>(renderer_, table_.directory);
    SDL_Texture* const shown = flex ? dmd_->draw(*flex) : nullptr;
    // In the middle of the space, as large as it goes without changing shape.
    const auto display = [&](float wide, float high) {
        if (!shown) {
            scoreBar(game.display(), wide, high);
            if (game.romRunning()) dotMatrix(wide, high);
            return;
        }
        SDL_SetRenderDrawColor(renderer_, 12, 12, 16, 255);
        const SDL_FRect back{0, 0, wide, high};
        SDL_RenderFillRectF(renderer_, &back);
        int across = 1, down = 1;
        SDL_QueryTexture(shown, nullptr, nullptr, &across, &down);
        const float scale = std::min(wide / float(across), high / float(down));
        const SDL_FRect to{(wide - float(across) * scale) / 2, (high - float(down) * scale) / 2,
                           float(across) * scale, float(down) * scale};
        SDL_RenderCopyF(renderer_, shown, nullptr, &to);
    };
    const float tw = std::max(1.f, table_.right - table_.left);
    const float th = tableHeight();
    // The backglass takes what the table leaves, or nothing if that is too
    // little to make anything out.
    const float wanted = panelWidth(h);
    float side = std::floor(std::clamp(w - wholeWidth(h) * std::max(1.f, zoom_), 0.f, wanted));
    if (side < wanted * 0.4f) side = 0;
    const int full = w;
    w -= int(side);
    // With no room beside the table the score display stays above it.
    const bool beside = beside_ && side > 0;
    const float bar = beside ? 0 : barHeight(h);
    const float fit = (h - bar) / th;
    scale_ = zoom_ > 1 ? fit * zoom_ : std::min(w / tw, fit);
    offsetX_ = (w - tw * scale_) / 2;
    offsetY_ = bar + (h - bar - th * scale_) / 2;
    // What does not fit is scrolled to where the ball is, without showing past
    // the edges of the table.
    const Vec2 seen{w / scale_, (h - bar) / scale_};
    follow(physics, seen.y);
    if (tw > seen.x + 0.5f)
        offsetX_ = std::clamp(w / 2.f - (camera_.x - table_.left) * scale_, w - tw * scale_, 0.f);
    if (th > seen.y + 0.5f)
        offsetY_ = bar + std::clamp((h - bar) / 2.f - camera_.y * scale_, h - bar - th * scale_, 0.f);

    // A table that never stops animating is repainted less often, so that this
    // takes only a part of the time and the ball stays smooth.
    const Uint64 started = SDL_GetPerformanceCounter();
    const bool paintNow = started >= nextPaint_;
    if (paintNow) follow(game);
    cacheLayers(game, int(std::lround(tw * scale_)), int(std::lround(th * scale_)));
    if (paintNow) {
        repaint(game);
        SDL_RenderFlush(renderer_);
        // A small machine gives it a tenth of the time rather than a quarter.
        const Uint64 rest = logfile::total() < 1536 ? 9 : 3;
        nextPaint_ = SDL_GetPerformanceCounter() + rest * (SDL_GetPerformanceCounter() - started);
    }
    const SDL_FRect area{offsetX_, offsetY_, tw * scale_, th * scale_};
    if (lighting_) makeLight(game, area);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    if (layers_[0]) SDL_RenderCopyF(renderer_, layers_[0], nullptr, &area);
    batching_ = true;  // parts and flippers: many small pieces
    for (const Shape& shape : scene_)
        if (shape.item >= 0 && !physics.dropped(shape.item) && game.visible(shape.source)) render(shape, true);
    for (const Shape& shape : scene_) {
        if (shape.flipper < 0 || !game.visible(shape.source)) continue;
        for (const Flipper& f : physics.flippers()) {
            if (f.item != shape.flipper) continue;
            const Vec2 home = table_.items[size_t(f.item)].center, moved{f.center.x - home.x, f.center.y - home.y};
            if (moved.x == 0 && moved.y == 0) {
                render(shape, false, f.angle - f.rest, f.center);
                continue;
            }
            Shape there = shape;
            for (SDL_Vertex& p : there.vertices) p.position.x += moved.x, p.position.y += moved.y;
            render(there, false, f.angle - f.rest, f.center);
        }
    }

    for (const Flipper& f : physics.flippers()) {
        const Item& it = table_.items[size_t(f.item)];
        auto colorOf = [&](const std::string& name, SDL_Color fallback) {
            auto m = table_.materials.find(name);
            if (m == table_.materials.end()) return fallback;
            const uint32_t c = m->second.color;
            return SDL_Color{Uint8(c), Uint8(c >> 8), Uint8(c >> 16), 255};
        };
        const Vec2 tip = f.tip();
        auto blade = [&](float height, float inset, SDL_Color color) {
            height_ = height;
            std::vector<Vec2> outline;
            for (int i = 0; i <= 12; ++i) outline.push_back(polar(f.center, f.angle + 90 + i * 15.f, f.baseRadius - inset));
            for (int i = 0; i <= 12; ++i) outline.push_back(polar(tip, f.angle - 90 + i * 15.f, f.endRadius - inset));
            fill(outline, color);
        };
        const SDL_Color band = colorOf(it.rubberMaterial, {200, 40, 40, 255});
        const SDL_Color dim{Uint8(band.r / 2), Uint8(band.g / 2), Uint8(band.b / 2), 255};
        for (float h = 10; h < 40; h += 6) blade(h, 0, dim);
        blade(40, 0, band);
        blade(40, 6, colorOf(it.material, {240, 200, 30, 255}));
        disc(f.center, 7, {90, 90, 95, 255});
        height_ = 0;
    }

    drawBatch();
    batching_ = false;

    if (physics.plungerVisible()) drawPlunger(physics, 255, game.launchPull());

    auto drawShadow = [&](const Ball& ball) {
        height_ = ball.z;
        disc({ball.pos.x + 7, ball.pos.y + 9}, Physics::kBallRadius, {0, 0, 0, 90});
        height_ = 0;
    };
    auto drawBall = [&](const Ball& ball, Uint8 alpha) {
        height_ = ball.z + Physics::kBallRadius;
        chrome(ball, alpha);
        height_ = 0;
    };
    // Balls waiting in the trough are under the apron, out of sight.
    const auto stored = [&](const Ball& ball) {
        if (ball.under) return true;
        if (ball.heldBy < 0) return false;
        const std::string name = lowered(table_.items[size_t(ball.heldBy)].name);
        return name.find("trough") != std::string::npos || name.find("drain") != std::string::npos;
    };
    constexpr float kRaised = 40;  // above this the ball is over the raised artwork
    for (const Ball& ball : physics.balls())
        if (ball.z < kRaised && !stored(ball)) drawShadow(ball);
    if (lighting_) glows(game, false);
    flash(game, false);
    if (layers_[1]) copyAbove(area);
    shake(game, area);
    // The plunger shows through the apron or cover over it.
    if (physics.plungerVisible()) drawPlunger(physics, 120, game.launchPull());
    if (lighting_) {
        if (lightMap_) SDL_RenderCopyF(renderer_, lightMap_, nullptr, &area);
        glows(game, true);
    }
    // Lowest first. Each is drawn over the lit picture, to stay solid steel, and
    // then what is higher than it goes back over it.
    std::vector<const Ball*> order;
    for (const Ball& ball : physics.balls())
        if (!stored(ball)) order.push_back(&ball);
    std::sort(order.begin(), order.end(), [](const Ball* a, const Ball* b) { return a->z < b->z; });
    for (const Ball* ball : order) {
        if (ball->z >= kRaised) drawShadow(*ball);
        drawBall(*ball, 255);
        // Waiting on the plunger it is in the open, though the apron's art,
        // standing higher, reaches across it from above.
        const Vec2 rod = physics.plungerDrawn(0);
        // Only where it rests, or is pulled back: further up, wires do cross over.
        const bool waiting = ball->z < 20 && std::fabs(ball->pos.x - rod.x) < 30 && ball->pos.y > rod.y - 60;
        if (!waiting) cover(game, *ball);
    }
    flash(game, true);
    if (outlines)
        for (int i = 0; i < int(table_.items.size()); ++i)
            if (!physics.dropped(i)) item(table_.items[size_t(i)]);
    if (!beside) display(float(w), bar);
    if (side <= 0) return;
    const SDL_FRect column{float(w), 0, side, float(h)};  // over what a zoomed table put there
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderFillRectF(renderer_, &column);
    float top = bar;
    if (beside) {
        const float high = std::floor(side * (screenShown_ == 2 ? float(flex->height) / float(std::max(1, flex->width))
                                                                : game.romRunning() ? 0.28f : 0.3f));
        const SDL_Rect screenful{full - int(side), 0, int(side), int(high)};
        SDL_RenderSetViewport(renderer_, &screenful);
        display(side, high);
        SDL_RenderSetViewport(renderer_, nullptr);
        top = high;
    }
    if (panel_) panel_->draw(game.backglass(), {float(full) - side, top, side, h - top});
}

void View::scoreBar(const std::vector<std::string>& lines, float width, float height) {
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer_, 12, 12, 16, 255);
    const SDL_FRect back{0, 0, width, height};
    SDL_RenderFillRectF(renderer_, &back);
    size_t longest = 12;
    for (const std::string& line : lines) longest = std::max(longest, std::min<size_t>(line.size(), 40));
    // Characters are 6 dots wide and lines 9 dots high.
    const float dot = std::max(1.f, std::floor(std::min(width / float(6 * longest + 4),
                                                        height / float(9 * std::max<size_t>(1, lines.size())))));
    SDL_SetRenderDrawColor(renderer_, 255, 176, 40, 255);
    float y = (height - dot * float(9 * lines.size() - 2)) / 2;
    for (const std::string& line : lines) {
        const std::string shown = line.substr(0, 40);
        drawText(renderer_, shown, (width - dot * float(6 * shown.size())) / 2, y, dot);
        y += 9 * dot;
    }
}
