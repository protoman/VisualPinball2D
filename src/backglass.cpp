// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
#include "backglass.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>

#include <SDL_image.h>

#include "rom.hpp"

namespace {

constexpr size_t kLargestFile = 128u << 20;
constexpr int kTallest = 1080;  // pictures are shrunk to this, to spare memory

struct Element {
    std::string name;
    std::map<std::string, std::string> attributes;
    std::string get(const char* key) const {
        const auto found = attributes.find(key);
        return found == attributes.end() ? std::string() : found->second;
    }
    int number(const char* key) const { return std::atoi(get(key).c_str()); }
};

// The opening tag at or after a position. Only what these files use: names and
// quoted attributes.
bool nextElement(const std::string& xml, size_t& at, Element& out) {
    while ((at = xml.find('<', at)) != std::string::npos) {
        ++at;
        if (at >= xml.size() || xml[at] == '/' || xml[at] == '?' || xml[at] == '!') continue;
        const size_t end = xml.find('>', at);
        if (end == std::string::npos) return false;
        size_t p = xml.find_first_of(" \t\r\n/>", at);
        out.name = xml.substr(at, p - at);
        out.attributes.clear();
        while (p < end) {
            p = xml.find_first_not_of(" \t\r\n/", p);
            const size_t equals = xml.find('=', p);
            if (equals == std::string::npos || equals > end) break;
            const size_t open = xml.find('"', equals);
            if (open == std::string::npos) break;
            const size_t close = xml.find('"', open + 1);
            if (close == std::string::npos) break;
            out.attributes[xml.substr(p, equals - p)] = xml.substr(open + 1, close - open - 1);
            p = close + 1;
        }
        at = end;
        return true;
    }
    return false;
}

std::vector<uint8_t> base64(const std::string& text) {
    std::vector<uint8_t> out;
    out.reserve(text.size() / 4 * 3);
    uint32_t bits = 0;
    int count = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '&') {  // line breaks are written as &#xD;&#xA;
            const size_t end = text.find(';', i);
            if (end == std::string::npos) break;
            i = end;
            continue;
        }
        int v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+') v = 62;
        else if (c == '/') v = 63;
        else continue;
        bits = bits << 6 | uint32_t(v);
        if ((count += 6) >= 8) out.push_back(uint8_t(bits >> (count -= 8)));
    }
    return out;
}

}  // namespace

std::string findBackglass(const std::string& table) {
    namespace fs = std::filesystem;
    const fs::path file(table);
    const std::string name = file.stem().string() + ".directb2s";
    const fs::path folder = file.has_parent_path() ? file.parent_path() : fs::path(".");
    std::error_code error;
    for (const fs::path& at : {folder / name, folder / ".." / "backglass" / name})
        if (fs::is_regular_file(at, error)) return at.string();
    return {};
}

bool loadBackglass(const std::string& path, Backglass& out) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in || size_t(in.tellg()) > kLargestFile) return false;
    std::string xml(size_t(in.tellg()), '\0');
    in.seekg(0);
    in.read(xml.data(), std::streamsize(xml.size()));
    size_t at = 0;
    Element e;
    while (nextElement(xml, at, e)) {
        if (e.name == "BackglassImage") {
            out.image = base64(e.get("Value"));
        } else if (e.name == "Bulb") {
            if (e.get("Visible") == "0" || (!e.get("Parent").empty() && e.get("Parent") != "Backglass")) continue;
            Backglass::Lamp l;
            l.romType = e.number("RomIDType");
            l.rom = e.number("RomID");
            l.inverted = e.number("RomInverted") != 0;
            l.initial = e.number("InitialState") != 0;
            l.id = e.number("B2SID");
            l.value = e.number("B2SValue");
            l.x = e.number("LocX");
            l.y = e.number("LocY");
            l.width = e.number("Width");
            l.height = e.number("Height");
            l.image = base64(e.get("Image"));
            if (!l.image.empty() && l.width > 0 && l.height > 0) out.lamps.push_back(std::move(l));
        } else if (e.name == "Score") {
            Backglass::Reel r;
            r.type = e.get("ReelType");
            if (r.type.rfind("EMR", 0) != 0) continue;  // lit digits are shown above the table
            r.player = e.number("B2SPlayerNo");
            r.digits = std::clamp(e.number("Digits"), 1, 16);
            r.x = e.number("LocX");
            r.y = e.number("LocY");
            r.width = e.number("Width");
            r.height = e.number("Height");
            out.reels.push_back(std::move(r));
        } else if (e.name == "Image" && !e.get("Name").empty()) {
            out.pictures[e.get("Name")] = base64(e.get("Image"));
        }
    }
    return !out.image.empty();
}

bool backglassLit(const Backglass::Lamp& lamp, const BackglassState& state) {
    const auto told = [&](int id) {
        const auto found = state.data.find(id);
        return found == state.data.end() ? int(lamp.initial) : found->second;
    };
    if (lamp.id > 0) {
        const int v = told(lamp.id);
        return lamp.value > 0 ? v == lamp.value : v != 0;
    }
    if (lamp.romType == 0 || lamp.rom <= 0) return lamp.initial;
    int v;
    if (!rom::running()) v = told(lamp.rom);  // a script may use the numbers itself
    else if (lamp.romType == 1) v = rom::lamp(lamp.rom);
    else if (lamp.romType == 2) v = rom::solenoid(lamp.rom);
    else v = rom::gi(lamp.rom - 1);
    return (v != 0) != lamp.inverted;
}

BackglassView::BackglassView(SDL_Renderer* renderer, const Backglass& glass) : renderer_(renderer), glass_(glass) {
    SDL_Surface* art = IMG_Load_RW(SDL_RWFromConstMem(glass.image.data(), int(glass.image.size())), 1);
    if (!art) return;
    width_ = art->w;
    height_ = art->h;
    SDL_FreeSurface(art);
    const float scale = std::min(1.f, float(kTallest) / float(height_));
    picture_ = load(glass.image, scale);
    if (!picture_) width_ = height_ = 0;
    for (const auto& lamp : glass.lamps) lamps_.push_back(load(lamp.image, scale));
    for (const auto& [name, file] : glass.pictures) digits_[name] = load(file, 1);
}

BackglassView::~BackglassView() {
    SDL_DestroyTexture(picture_);
    for (SDL_Texture* t : lamps_) SDL_DestroyTexture(t);
    for (auto& [name, t] : digits_) SDL_DestroyTexture(t);
}

SDL_Texture* BackglassView::load(const std::vector<uint8_t>& file, float scale) {
    if (file.empty()) return nullptr;
    SDL_Surface* raw = IMG_Load_RW(SDL_RWFromConstMem(file.data(), int(file.size())), 1);
    if (!raw) return nullptr;
    SDL_Surface* pixels = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_ARGB8888, 0);
    SDL_FreeSurface(raw);
    if (pixels && scale < 1) {
        SDL_Surface* small = SDL_CreateRGBSurfaceWithFormat(
            0, std::max(1, int(float(pixels->w) * scale)), std::max(1, int(float(pixels->h) * scale)), 32,
            SDL_PIXELFORMAT_ARGB8888);
        if (small) {
            SDL_SetSurfaceBlendMode(pixels, SDL_BLENDMODE_NONE);
            SDL_SoftStretchLinear(pixels, nullptr, small, nullptr);
            SDL_FreeSurface(pixels);
            pixels = small;
        }
    }
    SDL_Texture* texture = pixels ? SDL_CreateTextureFromSurface(renderer_, pixels) : nullptr;
    SDL_FreeSurface(pixels);
    if (texture) SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    return texture;
}

void BackglassView::draw(const BackglassState& state, const SDL_FRect& area) {
    if (!picture_) return;
    const float scale = std::min(area.w / float(width_), area.h / float(height_));
    const float left = area.x + (area.w - float(width_) * scale) / 2;
    const auto place = [&](float x, float y, float w, float h) {
        return SDL_FRect{left + x * scale, area.y + y * scale, w * scale, h * scale};
    };
    const SDL_FRect whole = place(0, 0, float(width_), float(height_));
    SDL_RenderCopyF(renderer_, picture_, nullptr, &whole);
    for (size_t i = 0; i < glass_.lamps.size(); ++i) {
        const auto& lamp = glass_.lamps[i];
        if (!lamps_[i] || !backglassLit(lamp, state)) continue;
        const SDL_FRect to = place(float(lamp.x), float(lamp.y), float(lamp.width), float(lamp.height));
        SDL_RenderCopyF(renderer_, lamps_[i], nullptr, &to);
    }
    for (const auto& reel : glass_.reels) {
        long value = 0;
        if (reel.player == 0) {
            const auto found = state.data.find(29);
            if (found != state.data.end()) value = found->second;
        } else if (const auto found = state.scores.find(reel.player); found != state.scores.end()) {
            value = found->second;
        }
        // The picture of digit n is named like that of 0, ending in n.
        const size_t stem = reel.type.find_last_not_of("0123456789") + 1;
        const int places = int(reel.type.size() - stem);
        const float cell = float(reel.width) / float(reel.digits);
        long rest = std::max(0L, value);
        // A single reel counts on past 9, as a credit wheel does.
        for (int d = reel.digits - 1; d >= 0; --d, rest /= 10) {
            char digit[32];
            std::snprintf(digit, sizeof digit, "%0*ld", places, reel.digits == 1 ? rest : rest % 10);
            auto found = digits_.find(reel.type.substr(0, stem) + digit);
            if (found == digits_.end() || !found->second) continue;
            const SDL_FRect to = place(float(reel.x) + float(d) * cell, float(reel.y), cell, float(reel.height));
            SDL_RenderCopyF(renderer_, found->second, nullptr, &to);
        }
    }
}
