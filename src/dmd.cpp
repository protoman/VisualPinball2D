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
#ifndef __PPU__
        if (loading.coming.valid()) loading.coming.wait();
#endif
        SDL_DestroyTexture(loading.texture);
    }
    SDL_DestroyTexture(canvas_);
}

// The pictures named by the script, beside the table, in its project folder or
// in the backglass folder. They are decoded on a thread of their own, so play
// does not stop for them.
void DmdView::clip(const FlexActor& a, const SDL_FRect& box, float zoom, float fade) {
    namespace fs = std::filesystem;
    const auto safe = [](std::string name) {
        name = name.substr(0, name.find('|'));  // options follow a bar
        std::replace(name.begin(), name.end(), '\\', '/');
        if (name.empty() || name[0] == '/' || name.find("..") != std::string::npos) return std::string();
        return name;
    };
    std::vector<std::string> names;
    for (const std::string& one : a.frames.empty() ? std::vector<std::string>{a.file} : a.frames)
        if (!safe(one).empty()) names.push_back(safe(one));
    if (names.empty()) return;
    std::string key;
    for (const std::string& name : names) key += name + "|";
    auto found = clips_.find(key);
    if (found == clips_.end()) {
        std::vector<std::string> files;
        std::error_code error;
        for (const std::string& name : names) {
            std::vector<fs::path> places{fs::path(folder_) / name, fs::path(folder_) / ".." / "backglass" / name};
            if (!project_.empty()) places.insert(places.begin(), fs::path(folder_) / project_ / name);
            for (const fs::path& next : places)
                if (fs::is_regular_file(next, error)) {
                    files.push_back(next.string());
                    break;
                }
        }
        found = clips_.emplace(key, Loading()).first;
        if (!files.empty()) {
            const int wide = width_, high = height_, frameMs = a.frameMs;
            const bool sequence = !a.frames.empty();
            const auto read = [files, wide, high, frameMs, sequence] {
                auto out = std::make_shared<Clip>();
                for (const std::string& path : files) {
                    IMG_Animation* movie = IMG_LoadAnimation(path.c_str());
                    for (int i = 0; movie && i < movie->count && int(out->frames.size()) < kMostFrames; ++i) {
                        out->wide = movie->w, out->high = movie->h;
                        // No larger than the display, to spare memory.
                        SDL_Surface* small = SDL_CreateRGBSurfaceWithFormat(
                            0, std::min(movie->w, wide), std::min(movie->h, high), 32, SDL_PIXELFORMAT_ARGB8888);
                        SDL_Surface* whole = SDL_ConvertSurfaceFormat(movie->frames[i], SDL_PIXELFORMAT_ARGB8888, 0);
                        if (small && whole) {
                            SDL_SetSurfaceBlendMode(whole, SDL_BLENDMODE_NONE);
                            SDL_SoftStretchLinear(whole, nullptr, small, nullptr);
                            out->frames.push_back(small);
                            out->delays.push_back(sequence ? frameMs : std::max(20, movie->delays[i]));
                            out->length += out->delays.back();
                            small = nullptr;
                        }
                        SDL_FreeSurface(small);
                        SDL_FreeSurface(whole);
                        if (sequence) break;
                    }
                    if (movie) IMG_FreeAnimation(movie);
                }
                return out;
            };
#ifdef __PPU__
            found->second.clip = read();  // no second thread there yet
#else
            found->second.coming = std::async(std::launch::async, read);
#endif
        }
    }
    Loading& l = found->second;
    const Uint64 now = SDL_GetTicks64();
#ifndef __PPU__
    if (l.coming.valid() && l.coming.wait_for(std::chrono::seconds(0)) == std::future_status::ready) l.clip = l.coming.get();
#endif
    // One that went out of sight starts again from its beginning.
    if (now - l.used > 250) l.at = 0;
    else if (!a.paused) l.at += double(now - l.used) * a.speed;
    l.used = now;
    if (l.seeks != a.seeks) l.seeks = a.seeks, l.at = a.seek * 1000.0;
    if (!l.clip || l.clip->frames.empty()) return;
    a.naturalWidth = float(l.clip->wide), a.naturalHeight = float(l.clip->high);
    a.length = float(l.clip->length) / 1000;
    const int length = std::max(1, l.clip->length);
    int at = a.loop ? int(std::fmod(l.at, double(length))) : int(std::min(l.at, double(length - 1)));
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
    if (l.texture) {
        // Its size in the box, then where it leans in it.
        const float nw = float(l.clip->wide) * zoom, nh = float(l.clip->high) * zoom;
        const float bw = box.w > 0 ? box.w : nw, bh = box.h > 0 ? box.h : nh;
        const float across = bw / nw, down = bh / nh;
        float w = bw, h = bh;
        switch (a.scaling) {
            case 0: w = nw * std::min(across, down), h = nh * std::min(across, down); break;
            case 1: w = nw * std::max(across, down), h = nh * std::max(across, down); break;
            case 2: w = bw, h = nh * across; break;
            case 3: w = nw * down, h = bh; break;
            case 5: h = nh; break;
            case 6: w = nw; break;
            case 7: w = nw, h = nh; break;
            default: break;
        }
        const SDL_FRect to{box.x + (bw - w) * float(a.content % 3) / 2, box.y + (bh - h) * float(a.content / 3) / 2, w, h};
        const SDL_Rect cut{int(box.x), int(box.y), int(std::ceil(bw)), int(std::ceil(bh))};
        SDL_RenderSetClipRect(renderer_, &cut);
        SDL_SetTextureBlendMode(l.texture, SDL_BLENDMODE_BLEND);
        SDL_SetTextureAlphaMod(l.texture, Uint8(255 * fade));
        SDL_RenderCopyF(renderer_, l.texture, nullptr, &to);
        SDL_RenderSetClipRect(renderer_, nullptr);
    }

    // Make room, oldest first.
    size_t held = 0;
    for (auto& [n, other] : clips_) held += other.clip ? 1 : 0;
    if (held <= kClipsKept) return;
    auto oldest = clips_.end();
    for (auto it = clips_.begin(); it != clips_.end(); ++it)
        if (it->second.clip && it->first != key && (oldest == clips_.end() || it->second.used < oldest->second.used))
            oldest = it;
    if (oldest == clips_.end()) return;
    SDL_DestroyTexture(oldest->second.texture);
    clips_.erase(oldest);
}

void DmdView::actor(const FlexActor& a, const Place& parent) {
    if (!a.visible) return;
    Place at = parent;
    at.zoom *= a.zoom, at.fade *= a.fade;
    // A zoomed one shrinks toward its own middle.
    at.x += a.x * parent.zoom + a.width * parent.zoom * (1 - a.zoom) / 2;
    at.y += a.y * parent.zoom + a.height * parent.zoom * (1 - a.zoom) / 2;
    float wide = a.width, high = a.height;
    if (a.fillParent) at.x = parent.x, at.y = parent.y, wide = parent.width, high = parent.height;
    at.width = wide, at.height = high;
    const float x = at.x, y = at.y, w = wide * at.zoom, h = high * at.zoom;
    const auto faded = [&](uint32_t c) {
        const auto part = [&](int shift) { return uint32_t(float((c >> shift) & 255) * at.fade); };
        colour(renderer_, part(0) | part(8) << 8 | part(16) << 16);
    };
    if (a.clearBackground && a.kind != FlexActor::Kind::Label) {
        const SDL_FRect box{x, y, w, h};
        colour(renderer_, 0);
        SDL_RenderFillRectF(renderer_, &box);
    }
    switch (a.kind) {
        case FlexActor::Kind::Group: break;
        case FlexActor::Kind::Frame: {
            const SDL_FRect box{x, y, w, h};
            if (a.fill) {
                faded(a.fillColor);
                SDL_RenderFillRectF(renderer_, &box);
            }
            faded(a.borderColor);
            const float t = a.thickness * at.zoom;
            for (const SDL_FRect& edge : {SDL_FRect{x, y, w, t}, SDL_FRect{x, y + h - t, w, t}, SDL_FRect{x, y, t, h},
                                          SDL_FRect{x + w - t, y, t, h}})
                if (t > 0) SDL_RenderFillRectF(renderer_, &edge);
            break;
        }
        case FlexActor::Kind::Video: clip(a, {x, y, w, h}, at.zoom, at.fade); break;
        case FlexActor::Kind::Label: {
            const float dot = std::max(0.5f, std::min(float(a.fontWidth) / 6, float(a.fontHeight) / 9)) * at.zoom;
            const float across = dot * float(6 * a.text.size()), down = float(a.fontHeight) * at.zoom;
            // With a box of its own the text leans within it; without one,
            // the position is the point the text is anchored by.
            const float left = w > 0 ? x + (w - across) * float(a.content % 3) / 2 : x - across * float(a.align % 3) / 2;
            const float top = (h > 0 ? y + (h - down) * float(a.content / 3) / 2 : y - down * float(a.align / 3) / 2) +
                              (down - 7 * dot) / 2;
            if (a.outline > 0) {
                faded(a.borderColor);
                for (const float dx : {-a.outline, a.outline})
                    for (const float dy : {-a.outline, a.outline})
                        drawText(renderer_, a.text, left + dx, top + dy, dot);
            }
            faded(a.color);
            drawText(renderer_, a.text, left, top, dot);
            break;
        }
    }
    const SDL_Rect cut{int(x), int(y), int(std::ceil(w)), int(std::ceil(h))};
    for (const FlexActor* child : a.children) {
        if (a.clip && a.kind == FlexActor::Kind::Group) SDL_RenderSetClipRect(renderer_, &cut);
        actor(*child, at);
    }
    if (a.clip) SDL_RenderSetClipRect(renderer_, nullptr);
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
    else {
        project_ = s.folder.find("..") == std::string::npos && !s.folder.empty() && s.folder[0] != '/' ? s.folder : "";
        std::replace(project_.begin(), project_.end(), '\\', '/');
        if (!project_.empty() && project_[0] == '.' && project_.size() > 1 && project_[1] == '/') project_.erase(0, 2);
        actor(s.stage, {0, 0, float(width_), float(height_), 1, 1});
    }
    SDL_SetRenderTarget(renderer_, screen::canvas());
    return canvas_;
}
