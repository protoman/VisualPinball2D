// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// The player's own choice of buttons, on one joystick or several, and of keys.
#pragma once
#include <SDL.h>
#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

// One thing on a joystick that can be pushed.
struct Source {
    std::string device;  // its kind, and which of that kind
    char kind = 'b';     // b button, h hat, a axis, k key
    int index = 0;
    int way = 0;         // hat: the direction's bit; axis: 1 or -1
    bool operator<(const Source& o) const {
        return std::tie(device, kind, index, way) < std::tie(o.device, o.kind, o.index, o.way);
    }
    bool operator==(const Source& o) const { return !(*this < o) && !(o < *this); }
};

// What there is to choose a button for, in the order it is asked.
struct Action {
    const char* name;
    SDL_GameControllerButton stands;  // the gamepad button it acts as
    bool needed;
};
inline const std::vector<Action>& actions() {
    static const std::vector<Action> all{
        {"LEFT FLIPPER", SDL_CONTROLLER_BUTTON_LEFTSHOULDER, true},
        {"RIGHT FLIPPER", SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, true},
        {"PLUNGER / SELECT", SDL_CONTROLLER_BUTTON_A, true},
        {"MENU / PAUSE", SDL_CONTROLLER_BUTTON_START, true},
        {"START GAME", SDL_CONTROLLER_BUTTON_Y, true},
        {"INSERT COIN", SDL_CONTROLLER_BUTTON_X, true},
        {"LEFT MAGNA SAVE", SDL_CONTROLLER_BUTTON_LEFTSTICK, false},
        {"RIGHT MAGNA SAVE", SDL_CONTROLLER_BUTTON_RIGHTSTICK, false},
        {"NUDGE LEFT", SDL_CONTROLLER_BUTTON_DPAD_LEFT, false},
        {"NUDGE RIGHT", SDL_CONTROLLER_BUTTON_DPAD_RIGHT, false},
        {"NUDGE UP", SDL_CONTROLLER_BUTTON_DPAD_UP, false},
        {"HOLD TO ZOOM", SDL_CONTROLLER_BUTTON_BACK, false},
    };
    return all;
}

struct Controls {
    // By the action's place in actions(); either may be left as it comes.
    std::map<size_t, Source> bound, keys;  // on joysticks, on the keyboard

    static Source key(SDL_Keycode code) { return {"keyboard", 'k', int(code), 0}; }

    bool uses(const std::string& device) const {
        for (const auto& [action, source] : bound)
            if (source.device == device) return true;
        return false;
    }
    // The gamepad button a source stands for, or -1.
    int button(const Source& s) const {
        for (const auto* map : {&bound, &keys})
            for (const auto& [action, source] : *map)
                if (source == s) return actions()[action].stands;
        return -1;
    }

    bool hasKey(SDL_GameControllerButton stands) const {
        for (const auto& [action, source] : keys)
            if (actions()[action].stands == stands) return true;
        return false;
    }
    // Takes a setup's choices, in which keys and joysticks may be mixed. What
    // was not touched at all stays as it was.
    void take(const Controls& chosen) {
        std::map<size_t, Source> sticks, board;
        for (const auto& [action, source] : chosen.bound) (source.kind == 'k' ? board : sticks)[action] = source;
        if (!sticks.empty()) bound = sticks;
        if (!board.empty()) keys = board;
    }

    void load(const std::string& path) {
        bound.clear();
        keys.clear();
        FILE* f = std::fopen(path.c_str(), "r");
        if (!f) return;
        unsigned action = 0;
        char device[80], kind = 0;
        int index = 0, way = 0;
        while (std::fscanf(f, "%u %79s %c %d %d", &action, device, &kind, &index, &way) == 5)
            if (action < actions().size()) (kind == 'k' ? keys : bound)[action] = {device, kind, index, way};
        std::fclose(f);
    }
    void save(const std::string& path) const {
        FILE* f = std::fopen(path.c_str(), "w");
        if (!f) return;
        for (const auto* map : {&bound, &keys})
            for (const auto& [action, s] : *map)
                std::fprintf(f, "%u %s %c %d %d\n", unsigned(action), s.device.c_str(), s.kind, s.index, s.way);
        std::fclose(f);
    }
};

// Turns what joysticks report into sources going down and up.
class Sources {
public:
    using Edge = std::pair<Source, bool>;  // and whether it went down

    // rest: where an axis lies when left alone, as a trigger's may be at an end.
    std::vector<Edge> read(const SDL_Event& e, const std::string& device, int rest = 0) {
        std::vector<Edge> out;
        const auto set = [&](const Source& s, bool down) {
            if (down ? held_.insert(s).second : held_.erase(s) != 0) out.push_back({s, down});
        };
        if (e.type == SDL_JOYBUTTONDOWN || e.type == SDL_JOYBUTTONUP) {
            set({device, 'b', e.jbutton.button, 0}, e.type == SDL_JOYBUTTONDOWN);
        } else if (e.type == SDL_JOYHATMOTION) {
            for (const int bit : {SDL_HAT_UP, SDL_HAT_RIGHT, SDL_HAT_DOWN, SDL_HAT_LEFT})
                set({device, 'h', e.jhat.hat, bit}, (e.jhat.value & bit) != 0);
        } else if (e.type == SDL_JOYAXISMOTION) {
            for (const int way : {1, -1}) {
                const Source s{device, 'a', e.jaxis.axis, way};
                // Pressed well past half way, released well before it, so it cannot chatter.
                const int moved = (e.jaxis.value - rest) * way;
                set(s, moved > (held_.count(s) ? 10000 : 16000));
            }
        }
        return out;
    }
    void forget(const std::string& device) {
        for (auto it = held_.begin(); it != held_.end();) it = it->device == device ? held_.erase(it) : std::next(it);
    }

private:
    std::set<Source> held_;
};

// Asks for each action's button in turn. As EmulationStation does, it starts
// when a button or key is held. From then on the buttons and keys of any device
// count, as controls may be spread over several, but an axis only on a device
// that has had a button used: one that drifts elsewhere says nothing.
class Setup {
public:
    static constexpr Uint32 kHold = 2000;     // ms: to start, or to leave
    static constexpr Uint32 kAxisHold = 150;  // an axis has to stay pushed
    Controls chosen;
    size_t at = 0;
    bool leave = false;            // the player wants out
    std::set<std::string> joined;  // the devices used; none until the start
    bool done() const { return at >= actions().size(); }

    void input(const Source& s, bool down, Uint32 now) {
        if (!down) {
            since_.erase(s);
            return;
        }
        if (s.kind == 'a') {
            if (joined.count(s.device)) since_[s] = now;
            return;
        }
        if (!joined.empty()) {
            joined.insert(s.device);
            press(s);
        }
        since_[s] = now;
    }
    void tick(Uint32 now) {
        for (auto it = since_.begin(); it != since_.end();) {
            const Source s = it->first;
            const Uint32 held = now - it->second;
            if (joined.empty()) {
                if (held >= kHold) {
                    joined.insert(s.device);
                    it = since_.erase(it);
                    continue;
                }
            } else if (s.kind == 'a') {
                if (held >= kAxisHold) {
                    press(s);
                    it = since_.erase(it);
                    continue;
                }
            } else if ((s.kind == 'b' || s.kind == 'k') && held >= kHold) {
                leave = true;
            }
            ++it;
        }
    }
    // How far along the hold that starts it is, from 0 to 1.
    float joining(Uint32 now) const {
        float most = 0;
        for (const auto& [s, when] : since_)
            if (joined.empty()) most = std::max(most, std::min(1.f, float(now - when) / kHold));
        return most;
    }

private:
    // The menu button, once chosen, passes over those the player can do
    // without; one already taken is not taken again.
    void press(const Source& s) {
        if (done()) return;
        const int taken = chosen.button(s);
        if (taken >= 0) {
            if (taken == SDL_CONTROLLER_BUTTON_START && !actions()[at].needed) ++at;
            return;
        }
        chosen.bound[at++] = s;
    }
    std::map<Source, Uint32> since_;  // what is down, and from when
};
