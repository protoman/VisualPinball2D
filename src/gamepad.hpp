// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// Makes every gamepad and joystick speak in gamepad buttons.
#pragma once
#include <SDL.h>
#include <set>
#include <string>
#include <utility>

class Gamepads {
public:
    // Takes up devices as they appear and turns sticks and triggers into the
    // buttons they stand for, rewriting the event. False if there is nothing
    // to act on.
    bool translate(SDL_Event& e) {
        if (e.type == SDL_JOYDEVICEADDED) {
            open(e.jdevice.which);
            return false;
        }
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
            case SDL_CONTROLLER_AXIS_TRIGGERLEFT: return push(e, axis.which, SDL_CONTROLLER_BUTTON_LEFTSHOULDER, value);
            case SDL_CONTROLLER_AXIS_TRIGGERRIGHT: return push(e, axis.which, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, value);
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
    static void open(int index) {
        // A joystick SDL has no layout for gets the common one. A layout can be
        // given in the SDL_GAMECONTROLLERCONFIG environment variable.
        if (!SDL_IsGameController(index)) {
            char guid[40];
            SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(index), guid, sizeof guid);
            SDL_GameControllerAddMapping(
                (std::string(guid) +
                 ",Joystick,a:b0,b:b1,x:b2,y:b3,leftshoulder:b4,rightshoulder:b5,back:b6,start:b7,"
                 "dpup:h0.1,dpright:h0.2,dpdown:h0.4,dpleft:h0.8,leftx:a0,lefty:a1,")
                    .c_str());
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
        return true;
    }

    std::set<std::pair<SDL_JoystickID, int>> pushed_;
};
