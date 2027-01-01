// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// Makes every gamepad and joystick speak in gamepad buttons.
#pragma once
#include <SDL.h>
#include <set>
#include <string>
#include <utility>
#include "controls.hpp"

class Gamepads {
public:
    Controls controls;

    // Whether a button event was made here, not by SDL. Its spare bytes hold the
    // mark: SDL does not clear them in its own, so one byte set is not enough.
    static bool ours(const SDL_Event& e) { return e.cbutton.padding1 == 0x5a && e.cbutton.padding2 == 0xc3; }
    static void mark(SDL_Event& e) { e.cbutton.padding1 = 0x5a, e.cbutton.padding2 = 0xc3; }

    // The kind of a joystick, and which one of that kind it is.
    static std::string deviceName(SDL_JoystickID which) {
        SDL_Joystick* stick = SDL_JoystickFromInstanceID(which);
        if (!stick) return {};
        const SDL_JoystickGUID guid = SDL_JoystickGetGUID(stick);
        int same = 0;
        for (int i = 0; i < SDL_NumJoysticks() && SDL_JoystickGetDeviceInstanceID(i) != which; ++i) {
            const SDL_JoystickGUID other = SDL_JoystickGetDeviceGUID(i);
            same += SDL_memcmp(&other, &guid, sizeof guid) == 0;
        }
        char text[40];
        SDL_JoystickGetGUIDString(guid, text, sizeof text);
        return std::string(text) + "#" + std::to_string(same);
    }

    // What went down or up in a joystick's own event.
    std::vector<Sources::Edge> read(const SDL_Event& e) {
        SDL_JoystickID which = -1;
        if (e.type == SDL_JOYBUTTONDOWN || e.type == SDL_JOYBUTTONUP) which = e.jbutton.which;
        else if (e.type == SDL_JOYHATMOTION) which = e.jhat.which;
        else if (e.type == SDL_JOYAXISMOTION) which = e.jaxis.which;
        else return {};
        Sint16 rest = 0;
        if (e.type == SDL_JOYAXISMOTION)
            if (SDL_Joystick* stick = SDL_JoystickFromInstanceID(which))
                if (!SDL_JoystickGetAxisInitialState(stick, e.jaxis.axis, &rest)) rest = 0;
        // A stick lies near the middle; a trigger or slider may lie anywhere.
        return sources_.read(e, deviceName(which), rest > -8000 && rest < 8000 ? 0 : rest);
    }

    // Whether a chosen button standing for this one is down.
    bool held(SDL_GameControllerButton button) const { return down_.count(button) != 0; }
    // Takes up devices as they appear and turns sticks and triggers into the
    // buttons they stand for, rewriting the event. False if there is nothing
    // to act on.
    bool translate(SDL_Event& e) {
        if (e.type == SDL_JOYDEVICEADDED) {
            open(e.jdevice.which);
            return false;
        }
        if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) return typed(e);
        if (e.type == SDL_JOYDEVICEREMOVED) {
            down_.clear();
            sources_ = {};
            return false;
        }
        if (e.type == SDL_JOYBUTTONDOWN || e.type == SDL_JOYBUTTONUP || e.type == SDL_JOYHATMOTION ||
            e.type == SDL_JOYAXISMOTION)
            return chosen(e);
        // A joystick whose buttons were chosen speaks only through them.
        const bool pressed = e.type == SDL_CONTROLLERBUTTONDOWN || e.type == SDL_CONTROLLERBUTTONUP;
        if (pressed && !ours(e) && controls.uses(deviceName(e.cbutton.which))) return false;
        if (e.type == SDL_CONTROLLERAXISMOTION && controls.uses(deviceName(e.caxis.which))) return false;
        if (e.type == SDL_CONTROLLERDEVICEREMOVED) {
            if (SDL_GameController* pad = SDL_GameControllerFromInstanceID(e.cdevice.which))
                SDL_GameControllerClose(pad);
            for (auto it = pushed_.begin(); it != pushed_.end();)
                it = it->first == e.cdevice.which ? pushed_.erase(it) : std::next(it);
            return true;
        }
        if (e.type != SDL_CONTROLLERAXISMOTION) return true;
        const SDL_ControllerAxisEvent axis = e.caxis;
        const int value = axis.value;
        switch (axis.axis) {
            case SDL_CONTROLLER_AXIS_TRIGGERLEFT: return push(e, axis.which, SDL_CONTROLLER_BUTTON_LEFTSTICK, value);
            case SDL_CONTROLLER_AXIS_TRIGGERRIGHT: return push(e, axis.which, SDL_CONTROLLER_BUTTON_RIGHTSTICK, value);
            case SDL_CONTROLLER_AXIS_LEFTX:
                return push(e, axis.which, SDL_CONTROLLER_BUTTON_DPAD_LEFT, -value) ||
                       push(e, axis.which, SDL_CONTROLLER_BUTTON_DPAD_RIGHT, value);
            case SDL_CONTROLLER_AXIS_LEFTY:
                return push(e, axis.which, SDL_CONTROLLER_BUTTON_DPAD_UP, -value) ||
                       push(e, axis.which, SDL_CONTROLLER_BUTTON_DPAD_DOWN, value);
            default: return false;
        }
    }

private:
    // A chosen key stands for its gamepad button; others are left as they are.
    bool typed(SDL_Event& e) {
        const SDL_Keycode code = e.key.keysym.sym;
        const int button = controls.button(Controls::key(code));
        const bool full = (e.key.keysym.mod & KMOD_ALT) && (code == SDLK_RETURN || code == SDLK_KP_ENTER);
        if (button < 0 || (full && e.type == SDL_KEYDOWN)) return true;
        if (e.key.repeat) return false;
        const bool down = e.type == SDL_KEYDOWN;
        if (down) down_.insert(button);
        else down_.erase(button);
        e = {};
        e.type = down ? SDL_CONTROLLERBUTTONDOWN : SDL_CONTROLLERBUTTONUP;
        e.cbutton.which = -1;
        e.cbutton.button = Uint8(button);
        e.cbutton.state = down ? SDL_PRESSED : SDL_RELEASED;
        mark(e);
        return true;
    }

    // Turns a joystick's event into the gamepad buttons chosen for it: the
    // first in the event itself, any more as events of their own.
    bool chosen(SDL_Event& e) {
        const SDL_JoystickID which = e.type == SDL_JOYHATMOTION ? e.jhat.which
                                     : e.type == SDL_JOYAXISMOTION ? e.jaxis.which
                                                                   : e.jbutton.which;
        if (!controls.uses(deviceName(which))) return false;
        bool first = true;
        SDL_Event out{};
        for (const auto& [source, down] : read(e)) {
            int button = controls.button(source);
            // A stick or d-pad not chosen for anything still moves as one.
            if (button < 0 && (source.kind == 'h' || (source.kind == 'a' && source.index < 2))) {
                const bool across = source.kind == 'h' ? (source.way & (SDL_HAT_LEFT | SDL_HAT_RIGHT)) != 0
                                                       : source.index == 0;
                const bool back = source.kind == 'h' ? (source.way & (SDL_HAT_LEFT | SDL_HAT_UP)) != 0 : source.way < 0;
                button = across ? (back ? SDL_CONTROLLER_BUTTON_DPAD_LEFT : SDL_CONTROLLER_BUTTON_DPAD_RIGHT)
                                : (back ? SDL_CONTROLLER_BUTTON_DPAD_UP : SDL_CONTROLLER_BUTTON_DPAD_DOWN);
            }
            // Nor is a d-pad that reports as buttons, as the PS3's does.
            if (button < 0 && source.kind == 'b') button = dpad(which, source.index);
            if (button < 0) continue;
            if (down) down_.insert(button);
            else down_.erase(button);
            SDL_Event made{};
            made.type = down ? SDL_CONTROLLERBUTTONDOWN : SDL_CONTROLLERBUTTONUP;
            made.cbutton.which = which;
            made.cbutton.button = Uint8(button);
            made.cbutton.state = down ? SDL_PRESSED : SDL_RELEASED;
            mark(made);
            if (first) out = made, first = false;
            else SDL_PushEvent(&made);
        }
        if (first) return false;
        e = out;
        return true;
    }

    // The d-pad direction a joystick's button is by its layout, or -1.
    static int dpad(SDL_JoystickID which, int index) {
        SDL_GameController* pad = SDL_GameControllerFromInstanceID(which);
        if (!pad) return -1;
        for (const auto way : {SDL_CONTROLLER_BUTTON_DPAD_UP, SDL_CONTROLLER_BUTTON_DPAD_DOWN,
                               SDL_CONTROLLER_BUTTON_DPAD_LEFT, SDL_CONTROLLER_BUTTON_DPAD_RIGHT}) {
            const SDL_GameControllerButtonBind bind = SDL_GameControllerGetBindForButton(pad, way);
            if (bind.bindType == SDL_CONTROLLER_BINDTYPE_BUTTON && bind.value.button == index) return way;
        }
        return -1;
    }

    static void open(int index) {
        // A joystick SDL has no layout for gets the common one. A layout can be
        // given in the SDL_GAMECONTROLLERCONFIG environment variable.
        if (!SDL_IsGameController(index)) {
            char guid[40];
            SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(index), guid, sizeof guid);
#ifdef __PPU__
            // The console's pad, by the numbers its SDL gives the buttons. The
            // triggers stand for the magna saves.
            const char* layout = ",PS3 Controller,a:b9,b:b10,x:b8,y:b11,leftshoulder:b13,rightshoulder:b12,"
                                 "lefttrigger:b15,righttrigger:b14,back:b7,start:b4,leftstick:b6,rightstick:b5,"
                                 "dpup:b3,dpright:b2,dpdown:b1,dpleft:b0,leftx:a0,lefty:a1,rightx:a2,righty:a3,";
#else
            const char* layout = ",Joystick,a:b0,b:b1,x:b2,y:b3,leftshoulder:b4,rightshoulder:b5,back:b6,start:b7,"
                                 "dpup:h0.1,dpright:h0.2,dpdown:h0.4,dpleft:h0.8,leftx:a0,lefty:a1,";
#endif
            SDL_GameControllerAddMapping((std::string(guid) + layout).c_str());
        }
        if (SDL_IsGameController(index) &&
            !SDL_GameControllerFromInstanceID(SDL_JoystickGetDeviceInstanceID(index)))
            SDL_GameControllerOpen(index);
    }

    // Pressed well past half way, released well before it, so it cannot chatter.
    bool push(SDL_Event& e, SDL_JoystickID which, SDL_GameControllerButton button, int value) {
        const std::pair<SDL_JoystickID, int> key{which, button};
        const bool was = pushed_.count(key) != 0;
        if (was ? value > 10000 : value < 16000) return false;
        if (was) pushed_.erase(key);
        else pushed_.insert(key);
        e = {};
        e.type = was ? SDL_CONTROLLERBUTTONUP : SDL_CONTROLLERBUTTONDOWN;
        e.cbutton.which = which;
        e.cbutton.button = Uint8(button);
        e.cbutton.state = was ? SDL_RELEASED : SDL_PRESSED;
        mark(e);
        return true;
    }

    std::set<std::pair<SDL_JoystickID, int>> pushed_;
    Sources sources_;
    std::set<int> down_;
};
