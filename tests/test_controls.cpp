// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// The player's own buttons: what joysticks report, and the setup that asks.
#include <cstdio>
#include "controls.hpp"

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("%s:%d failed: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

static SDL_Event button(Uint8 which, bool down) {
    SDL_Event e{};
    e.type = down ? SDL_JOYBUTTONDOWN : SDL_JOYBUTTONUP;
    e.jbutton.button = which;
    return e;
}
static SDL_Event axis(Sint16 value) {
    SDL_Event e{};
    e.type = SDL_JOYAXISMOTION;
    e.jaxis.axis = 2;
    e.jaxis.value = value;
    return e;
}

int main(int, char** argv) {
    Sources sources;
    auto edges = sources.read(button(3, true), "pad#0");
    CHECK(edges.size() == 1 && edges[0].second && edges[0].first.index == 3);
    CHECK(sources.read(button(3, true), "pad#0").empty());  // still down
    CHECK(sources.read(button(3, false), "pad#0").size() == 1);
    // An axis goes down once, past half way, and up again only well back.
    CHECK(sources.read(axis(12000), "pad#0").empty());
    CHECK(sources.read(axis(20000), "pad#0").size() == 1);
    CHECK(sources.read(axis(12000), "pad#0").empty());
    CHECK(sources.read(axis(0), "pad#0").size() == 1);
    // A trigger rests at one end.
    CHECK(sources.read(axis(-32768), "pad#1", -32768).empty());
    CHECK(sources.read(axis(0), "pad#1", -32768).size() == 1);

    SDL_Event hat{};
    hat.type = SDL_JOYHATMOTION;
    hat.jhat.value = SDL_HAT_LEFTUP;
    CHECK(sources.read(hat, "pad#0").size() == 2);

    // Setup: two joysticks and the keyboard, mixed.
    Setup setup;
    Uint32 now = 0;
    const auto at = [](const char* device, int index) { return Source{device, 'b', index, 0}; };
    const auto tap = [&](const Source& s) {
        setup.input(s, true, now);
        setup.tick(now += 50);
        setup.input(s, false, now += 50);
    };
    const auto hold = [&](const Source& s) {
        setup.input(s, true, now);
        setup.tick(now += Setup::kHold);
        setup.input(s, false, now);
    };
    tap(at("pad#0", 4));  // not joined yet: a tap says nothing
    const Source drift{"noisy#0", 'a', 0, 1};
    setup.input(drift, true, now);
    setup.tick(now += 5000);  // nor does an axis join, however long
    CHECK(setup.joined.empty() && setup.at == 0 && !setup.leave);
    hold(at("pad#0", 0));
    CHECK(setup.joined.count("pad#0") && setup.at == 0);  // the hold only joins
    const Source other{"pad#1", 'a', 1, 1};
    setup.input(other, true, now);  // an unused controller's axis says nothing
    setup.tick(now += 5000);
    setup.input(other, false, now);
    CHECK(setup.at == 0);
    tap(at("pad#1", 2));  // left flipper, on another controller than the start
    CHECK(setup.at == 1 && setup.joined.count("pad#1"));
    tap(at("pad#1", 2));   // taken: not twice
    CHECK(setup.at == 1);
    // An axis of a joined one counts only if it stays.
    const Source trigger{"pad#0", 'a', 2, 1};
    setup.input(trigger, true, now);
    setup.tick(now += 100);
    setup.input(trigger, false, now);
    setup.tick(now += 1000);
    CHECK(setup.at == 1);
    tap(at("pad#0", 5));
    tap(at("pad#0", 0));
    tap(at("pad#0", 9));  // menu
    tap(at("pad#0", 9));  // a needed one is not passed over
    CHECK(setup.at == 4);
    tap(at("pad#1", 0));  // start, on the second joystick
    tap(Controls::key(SDLK_c));  // coin, on the keyboard
    CHECK(!setup.leave);
    while (!setup.done()) tap(at("pad#0", 9));  // menu passes over the rest
    CHECK(setup.chosen.bound.size() == 6);
    hold(at("pad#0", 3));
    CHECK(setup.leave);

    Controls controls;
    controls.take(setup.chosen);
    CHECK(controls.bound.size() == 5 && controls.keys.size() == 1);
    CHECK(controls.uses("pad#0") && controls.uses("pad#1") && !controls.uses("pad#2"));
    CHECK(controls.button(at("pad#1", 0)) == SDL_CONTROLLER_BUTTON_Y);
    CHECK(controls.button(Controls::key(SDLK_c)) == SDL_CONTROLLER_BUTTON_X);
    CHECK(controls.hasKey(SDL_CONTROLLER_BUTTON_X) && !controls.hasKey(SDL_CONTROLLER_BUTTON_A));

    const std::string file = std::string(argv[0]) + ".txt";
    controls.save(file);
    Controls again;
    again.load(file);
    CHECK(again.bound == controls.bound && again.keys == controls.keys);
    std::remove(file.c_str());

    if (!failures) std::printf("controls: all checks passed\n");
    return failures ? 1 : 0;
}
