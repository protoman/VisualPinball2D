// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
#include "backglass.hpp"
#include "dmd.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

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
    std::map<int, Backglass::Led> rows;  // every score display, in the order of their numbers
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
            l.bulb = e.number("ID");
            l.id = e.number("B2SID");
            l.value = e.number("B2SValue");
            l.x = e.number("LocX");
            l.y = e.number("LocY");
            l.width = e.number("Width");
            l.height = e.number("Height");
            l.image = base64(e.get("Image"));
            if (!l.image.empty() && l.width > 0 && l.height > 0) out.lamps.push_back(std::move(l));
        } else if (e.name == "Animation") {
            Backglass::Animation a;
            a.name = e.get("Name");
            a.interval = std::clamp(e.number("Interval"), 10, 10000);
            a.loops = std::max(0, e.number("Loops"));
            a.autostart = e.number("StartAnimationAtBackglassStartup") != 0;
            a.stops = e.number("AnimationStopBehaviour");
            if (e.get("AnimationStopBehaviour").empty() && e.get("RunAnimationTilEnd") == "1") a.stops = 2;
            a.random = e.get("RandomStart") == "1";
            a.dark = e.number("LightsStateAtAnimationStart") == 3 || e.get("AllLightsOffAtAnimationStart") == "1";
            // Triggers, by commas: a number with L, S, G or GI before it for
            // lamp, solenoid or lighting string, and I before that to invert.
            std::stringstream joins(e.get("IDJoin"));
            for (std::string one; std::getline(joins, one, ',') && a.joins.size() < 100;) {
                Backglass::Animation::Join join;
                size_t at = 0;
                const auto letter = [&](char c) {
                    if (at >= one.size() || std::toupper(static_cast<unsigned char>(one[at])) != c) return false;
                    ++at;
                    return true;
                };
                while (at < one.size() && one[at] == ' ') ++at;
                join.inverted = letter('I');
                if (letter('S')) join.type = 2;
                else if (letter('G')) join.type = 3, letter('I');
                else letter('L');
                if (at < one.size()) join.id = std::atoi(one.c_str() + at);
                if (join.id > 0) a.joins.push_back(join);
            }
            if (out.animations.size() < 100) out.animations.push_back(std::move(a));
        } else if (e.name == "AnimationStep") {
            if (out.animations.empty() || out.animations.back().steps.size() >= 1000) continue;
            const auto list = [&e](const char* name) {
                std::vector<int> ids;
                std::stringstream in(e.get(name));
                for (std::string one; std::getline(in, one, ',') && ids.size() < 1000;) ids.push_back(std::atoi(one.c_str()));
                return ids;
            };
            out.animations.back().steps.push_back(
                {list("On"), list("Off"), std::clamp(e.number("WaitLoopsAfterOn"), 0, 1000),
                 std::clamp(e.number("WaitLoopsAfterOff"), 0, 1000)});
        } else if (e.name == "Score") {
            const int digits = std::clamp(e.number("Digits"), 1, 32);
            if (e.get("ReelType").rfind("EMR", 0) != 0) {
                Backglass::Led l;
                l.digits = digits;
                l.x = e.number("LocX");
                l.y = e.number("LocY");
                l.width = e.number("Width");
                l.height = e.number("Height");
                int r = 0, g = 0, b = 0;
                if (std::sscanf(e.get("ReelLitColor").c_str(), "%d.%d.%d", &r, &g, &b) == 3)
                    l.r = uint8_t(r), l.g = uint8_t(g), l.b = uint8_t(b);
                rows[e.number("ID")] = l;
                continue;
            }
            rows[e.number("ID")].digits = digits;  // numbered along with the rest
            Backglass::Reel r;
            r.type = e.get("ReelType");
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
    int next = 1;
    for (auto& [id, row] : rows) {
        row.first = next;
        next += row.digits;
        if (row.width > 0 && row.height > 0) out.leds.push_back(row);
    }
    return !out.image.empty();
}

namespace {
// How many intervals one round of an animation takes.
long roundOf(const Backglass::Animation& a) {
    long whole = 0;
    for (const auto& step : a.steps)
        whole += (step.on.empty() ? 0 : std::max(1, step.waitOn)) + (step.off.empty() ? 0 : std::max(1, step.waitOff));
    return whole;
}
}  // namespace

std::map<int, bool> AnimationPlayer::update(const BackglassState& state, uint32_t now, bool& dark) {
    const auto play = [&](size_t i) {
        running_[i].playing = true, running_[i].since = now, running_[i].stopRound = -1;
    };
    // Whether a trigger is on: from the game ROM, or a number the script sets.
    const auto on = [&](int type, int id) {
        const auto told = state.data.find(id);
        bool value = told != state.data.end() && told->second != 0;
        if (rom::running()) {
            if (type == 1) value = value || rom::lamp(id) != 0;
            else if (type == 2) value = value || rom::solenoid(id) != 0;
            else value = value || rom::gi(id - 1) > 4;
        }
        return value;
    };
    std::map<std::pair<int, int>, bool> seen;
    for (size_t i = 0; i < glass_.animations.size(); ++i) {
        const auto& a = glass_.animations[i];
        Running& run = running_[i];
        if (!run.begun && a.autostart) play(i);
        run.begun = true;
        const auto started = state.animations.find(a.name);
        const unsigned start = started != state.animations.end() ? started->second : 0;
        if (start != run.start) {
            if (start) play(i);
            else run.playing = false;
            run.start = start;
        }
        for (const auto& join : a.joins) seen.emplace(std::make_pair(join.type, join.id), on(join.type, join.id));
    }
    for (const auto& [trigger, value] : seen) {
        const bool before = triggers_[trigger];
        if (before == value) continue;
        triggers_[trigger] = value;
        std::vector<size_t> choice;  // those to pick one of
        bool busy = false;
        for (size_t i = 0; i < glass_.animations.size(); ++i) {
            const auto& a = glass_.animations[i];
            for (const auto& join : a.joins) {
                if (join.type != trigger.first || join.id != trigger.second) continue;
                if (a.random) {
                    choice.push_back(i);
                    busy = busy || running_[i].playing;
                } else if (value != join.inverted) {
                    if (!running_[i].playing) play(i);
                } else if (a.stops <= 1) {
                    running_[i].playing = false;
                } else if (running_[i].playing && roundOf(a) > 0) {
                    running_[i].stopRound = long(now - running_[i].since) / a.interval / roundOf(a);
                }
            }
        }
        if (choice.empty()) continue;
        if (value && !busy) {
            size_t next = choice[now % choice.size()];
            if (int(next) == picked_) next = choice[(now + 1) % choice.size()];
            picked_ = int(next);
            play(next);
        } else if (!value && picked_ >= 0) {
            running_[size_t(picked_)].playing = false;
        }
    }
    std::map<int, bool> held;
    dark = false;
    for (size_t i = 0; i < glass_.animations.size(); ++i) {
        const auto& a = glass_.animations[i];
        Running& run = running_[i];
        if (!run.playing) continue;
        const long whole = roundOf(a), at = long(now - run.since) / a.interval;
        if (whole <= 0 || (a.loops > 0 && at >= whole * a.loops) || (run.stopRound >= 0 && at / whole > run.stopRound)) {
            run.playing = false;
            continue;
        }
        dark = dark || a.dark;
        for (const auto& [bulb, lit] : animationAt(a, long(now - run.since))) held[bulb] = lit;
    }
    return held;
}

std::map<int, bool> animationAt(const Backglass::Animation& a, long ms) {
    // In order: a step's "on" lamps and its wait, then its "off" lamps and wait.
    const long whole = roundOf(a);
    std::map<int, bool> held;
    if (whole <= 0 || ms < 0) return held;
    long at = ms / a.interval;
    if (a.loops > 0 && at >= whole * a.loops) return held;
    const bool again = at >= whole;  // what the last round left still stands
    at %= whole;
    for (int round = again ? 0 : 1; round < 2; ++round) {
        long t = 0;
        for (const auto& step : a.steps) {
            for (const bool on : {true, false}) {
                const auto& bulbs = on ? step.on : step.off;
                if (bulbs.empty()) continue;
                if (round == 1 && t > at) return held;
                for (const int bulb : bulbs) held[bulb] = on;
                t += std::max(1, on ? step.waitOn : step.waitOff);
            }
        }
    }
    return held;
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

BackglassView::BackglassView(SDL_Renderer* renderer, const Backglass& glass)
    : renderer_(renderer), glass_(glass), animations_(glass) {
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
    bool dark = false;
    const std::map<int, bool> held = animations_.update(state, SDL_GetTicks(), dark);
    for (size_t i = 0; i < glass_.lamps.size(); ++i) {
        const auto& lamp = glass_.lamps[i];
        const auto animated = held.find(lamp.bulb);
        if (!lamps_[i] || !(animated != held.end() ? animated->second : !dark && backglassLit(lamp, state))) continue;
        const SDL_FRect to = place(float(lamp.x), float(lamp.y), float(lamp.width), float(lamp.height));
        SDL_RenderCopyF(renderer_, lamps_[i], nullptr, &to);
    }
    for (const auto& row : glass_.leds) {
        const float cell = float(row.width) / float(row.digits);
        for (int d = 0; d < row.digits; ++d) {
            const auto found = state.leds.find(row.first + d);
            if (found == state.leds.end() || !found->second) continue;
            const SDL_FRect to = place(float(row.x) + float(d) * cell + cell * 0.1f, float(row.y),
                                       cell * 0.8f, float(row.height));
            SDL_SetRenderDrawColor(renderer_, row.r, row.g, row.b, 255);
            drawSegmentDigit(renderer_, found->second, to, std::max(1.f, to.w / 8));
        }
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
