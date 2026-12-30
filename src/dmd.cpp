// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
#include "dmd.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>

#include <SDL_image.h>

#include "font.hpp"
#include "screen.hpp"

namespace {

constexpr size_t kClipsKept = 3;  // decoded clips are large
constexpr int kMostFrames = 300;

void colour(SDL_Renderer* renderer, uint32_t c) {
    SDL_SetRenderDrawColor(renderer, Uint8(c), Uint8(c >> 8), Uint8(c >> 16), 255);
}

}  // namespace

DmdView::Clip::~Clip() {
    for (SDL_Surface* s : frames) SDL_FreeSurface(s);
}

DmdView::DmdView(SDL_Renderer* renderer, std::string tableFolder)
    : renderer_(renderer), folder_(std::move(tableFolder)) {}

DmdView::~DmdView() {
    for (auto& [name, loading] : clips_) {
        if (loading.coming.valid()) loading.coming.wait();
        SDL_DestroyTexture(loading.texture);
    }
    SDL_DestroyTexture(canvas_);
}

// The clip named by the script, beside the table or in the backglass folder.
// It is decoded on a thread of its own, so play does not stop for it.
void DmdView::clip(const FlexActor& a, const SDL_FRect& to) {
    namespace fs = std::filesystem;
    std::string name = a.file.substr(0, a.file.find('|'));  // options follow a bar
    std::replace(name.begin(), name.end(), '\\', '/');
    if (name.empty() || name[0] == '/' || name.find("..") != std::string::npos) return;
    auto found = clips_.find(name);
    if (found == clips_.end()) {
        fs::path file;
        std::error_code error;
        for (const fs::path& next : {fs::path(folder_) / name, fs::path(folder_) / ".." / "backglass" / name})
            if (file.empty() && fs::is_regular_file(next, error)) file = next;
        found = clips_.emplace(name, Loading()).first;
        if (!file.empty()) {
            const int wide = width_, high = height_;
            found->second.coming = std::async(std::launch::async, [path = file.string(), wide, high] {
                auto out = std::make_shared<Clip>();
                IMG_Animation* movie = IMG_LoadAnimation(path.c_str());
                for (int i = 0; movie && i < std::min(movie->count, kMostFrames); ++i) {
                    // No larger than the display, to spare memory.
                    SDL_Surface* small = SDL_CreateRGBSurfaceWithFormat(
                        0, std::min(movie->w, wide), std::min(movie->h, high), 32, SDL_PIXELFORMAT_ARGB8888);
                    SDL_Surface* whole = SDL_ConvertSurfaceFormat(movie->frames[i], SDL_PIXELFORMAT_ARGB8888, 0);
                    if (small && whole) {
                        SDL_SetSurfaceBlendMode(whole, SDL_BLENDMODE_NONE);
                        SDL_SoftStretchLinear(whole, nullptr, small, nullptr);
                        out->frames.push_back(small);
                        out->delays.push_back(std::max(20, movie->delays[i]));
                        out->length += out->delays.back();
                        small = nullptr;
                    }
                    SDL_FreeSurface(small);
                    SDL_FreeSurface(whole);
                }
                if (movie) IMG_FreeAnimation(movie);
                return out;
            });
        }
    }
    Loading& l = found->second;
    const Uint64 now = SDL_GetTicks64();
    if (l.coming.valid() && l.coming.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        l.clip = l.coming.get();
        l.since = now;
    }
    // One that went out of sight starts again from its beginning.
    if (now - l.used > 250) l.since = now;
    l.used = now;
    if (!l.clip || l.clip->frames.empty()) return;
    int at = int(now - l.since);
    at = a.loop ? at % l.clip->length : std::min(at, l.clip->length - 1);
    int frame = 0;
    while (frame + 1 < int(l.clip->frames.size()) && at >= l.clip->delays[size_t(frame)])
        at -= l.clip->delays[size_t(frame++)];
    SDL_Surface* s = l.clip->frames[size_t(frame)];
    if (!l.texture) {
        l.texture = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, s->w, s->h);
        l.shown = -1;
    }
    if (l.texture && l.shown != frame) {
        SDL_UpdateTexture(l.texture, nullptr, s->pixels, s->pitch);
        l.shown = frame;
    }
    if (l.texture) SDL_RenderCopyF(renderer_, l.texture, nullptr, &to);

    // Make room, oldest first.
    size_t held = 0;
    for (auto& [n, other] : clips_) held += other.clip ? 1 : 0;
    if (held <= kClipsKept) return;
    auto oldest = clips_.end();
    for (auto it = clips_.begin(); it != clips_.end(); ++it)
        if (it->second.clip && it->first != name && (oldest == clips_.end() || it->second.used < oldest->second.used))
            oldest = it;
    if (oldest == clips_.end()) return;
    SDL_DestroyTexture(oldest->second.texture);
    clips_.erase(oldest);
}

void DmdView::actor(const FlexActor& a, float x, float y) {
    if (!a.visible) return;
    x += a.x;
    y += a.y;
    switch (a.kind) {
        case FlexActor::Kind::Group: break;
        case FlexActor::Kind::Frame: {
            const SDL_FRect box{x, y, a.width, a.height};
            if (a.fill) {
                colour(renderer_, a.fillColor);
                SDL_RenderFillRectF(renderer_, &box);
            }
            colour(renderer_, a.borderColor);
            const float t = a.thickness;
            for (const SDL_FRect& edge : {SDL_FRect{x, y, a.width, t}, SDL_FRect{x, y + a.height - t, a.width, t},
                                          SDL_FRect{x, y, t, a.height}, SDL_FRect{x + a.width - t, y, t, a.height}})
                if (t > 0) SDL_RenderFillRectF(renderer_, &edge);
            break;
        }
        case FlexActor::Kind::Video:
            clip(a, {x, y, a.width > 0 ? a.width : float(width_), a.height > 0 ? a.height : float(height_)});
            break;
        case FlexActor::Kind::Label: {
            const float dot = std::max(0.5f, std::min(float(a.fontWidth) / 6, float(a.fontHeight) / 9));
            const float wide = dot * float(6 * a.text.size()), high = float(a.fontHeight);
            const float left = x - wide * float(a.align % 3) / 2;
            const float top = y - high * float(a.align / 3) / 2 + (high - 7 * dot) / 2;
            if (a.outline > 0) {
                colour(renderer_, a.borderColor);
                for (const float dx : {-a.outline, a.outline})
                    for (const float dy : {-a.outline, a.outline})
                        drawText(renderer_, a.text, left + dx, top + dy, dot);
            }
            colour(renderer_, a.color);
            drawText(renderer_, a.text, left, top, dot);
            break;
        }
    }
    for (const FlexActor* child : a.children) actor(*child, x, y);
}

void drawSegmentDigit(SDL_Renderer* renderer, uint32_t bits, const SDL_FRect& at, float t) {
    const float x = at.x, y = at.y, w = at.w, h = at.h;
    const float mx = x + w / 2, my = y + h / 2, r = x + w, b = y + h;
    // In the order of the bits: a b c d e f g1 dp h j k g2 l m n.
    const float line[15][4] = {{x, y, r, y},     {r, y, r, my},   {r, my, r, b},   {x, b, r, b},
                               {x, my, x, b},    {x, y, x, my},   {x, my, mx, my}, {r + t, b, r + t, b},
                               {x, y, mx, my},   {mx, y, mx, my}, {r, y, mx, my},  {mx, my, r, my},
                               {mx, my, r, b},   {mx, my, mx, b}, {mx, my, x, b}};
    for (int bit = 0; bit < 15; ++bit) {
        if (!(bits & (1u << bit))) continue;
        const float* l = line[bit];
        // A thick line, as squares along it.
        const int steps = std::max(1, int(std::hypot(l[2] - l[0], l[3] - l[1]) / (t / 2)));
        for (int k = 0; k <= steps; ++k) {
            const float u = float(k) / float(steps);
            const SDL_FRect dot{l[0] + (l[2] - l[0]) * u - t / 2, l[1] + (l[3] - l[1]) * u - t / 2, t, t};
            SDL_RenderFillRectF(renderer, &dot);
        }
    }
}

void DmdView::segments(const FlexScreen& s) {
    constexpr int kAcross = 16;
    const float wide = float(width_) / kAcross, high = float(height_) / 2;
    const float w = wide * 0.72f, h = high * 0.8f, t = std::max(1.f, wide / 9);
    for (size_t i = 0; i < s.segments.size() && i < 2 * kAcross; ++i) {
        colour(renderer_, s.color);
        drawSegmentDigit(renderer_, s.segments[i],
                         {float(i % kAcross) * wide + (wide - w) / 2, float(i / kAcross) * high + (high - h) / 2, w, h}, t);
    }
}

SDL_Texture* DmdView::draw(const FlexScreen& s) {
    // Segment displays are drawn finer than the dots they stand for.
    const bool text = s.stage.children.empty();
    const int scale = text ? 4 : 1;
    const int w = std::clamp(s.width, 16, 1920) * scale, h = std::clamp(s.height, 8, 1080) * scale;
    if (!canvas_ || w != width_ || h != height_) {
        SDL_DestroyTexture(canvas_);
        canvas_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
        width_ = w;
        height_ = h;
    }
    if (!canvas_ || SDL_SetRenderTarget(renderer_, canvas_) != 0) return nullptr;
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(renderer_, 10, 8, 8, 255);
    SDL_RenderClear(renderer_);
    if (text) segments(s);
    else actor(s.stage, 0, 0);
    SDL_SetRenderTarget(renderer_, screen::canvas());
    return canvas_;
}
