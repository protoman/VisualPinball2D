// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include "audio.hpp"
#include "backglass.hpp"
#include "font.hpp"
#include "game.hpp"
#include "gamepad.hpp"
#include "log.hpp"
#include "rom.hpp"
#include "screen.hpp"
#include "table.hpp"
#include "runner.hpp"
#include "view.hpp"
#ifdef __PPU__
#include "ps3/home.hpp"
#endif

namespace {
namespace fs = std::filesystem;

struct Options {
    std::string screenshot;
    bool useScript = true, mute = false, unlit = false, started = false;
    int warmup = 0;  // milliseconds to simulate before the first frame
    bool paused = false;  // with the menu up
    bool beside = false;  // display beside the table
    bool tableOptions = false;  // with the table's options open
    int turn = -1;        // for tate mode; below 0: as remembered
    bool setup = false;   // start at the controller setup
    std::string saves;    // folder for what tables remember; empty keeps nothing
};

bool saveScreenshot(SDL_Renderer* renderer, const std::string& path) {
    int w = 0, h = 0;
    SDL_GetRendererOutputSize(renderer, &w, &h);
    SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
    const bool saved = s && !SDL_RenderReadPixels(renderer, nullptr, s->format->format, s->pixels, s->pitch) &&
                       !SDL_SaveBMP(s, path.c_str());
    if (!saved) std::fprintf(stderr, "screenshot failed: %s\n", SDL_GetError());
    SDL_FreeSurface(s);
    return saved;
}

// Shown while a table is read and prepared, which can take several seconds.
void loading(SDL_Renderer* renderer, const std::string& name, const char* stage, int step) {
    constexpr int kSteps = 3;
    logfile::stage = std::string(stage) + " " + name;
    logfile::line("%s", logfile::stage.c_str());
    SDL_PumpEvents();  // or the desktop may think the program has hung
    int w = 0, h = 0;
    screen::begin(renderer);
    screen::size(renderer, &w, &h);
    SDL_SetRenderDrawColor(renderer, 12, 12, 18, 255);
    SDL_RenderClear(renderer);
    const float dot = std::max(2.f, std::floor(std::min(float(w) / 200, float(h) / 400)));
    const size_t columns = std::max<size_t>(1, size_t((float(w) - 8 * dot) / (6 * dot)));
    const auto line = [&](const std::string& text, float y) {
        const std::string shown = text.substr(0, columns);
        drawText(renderer, shown, (float(w) - 6 * dot * float(shown.size())) / 2, y, dot);
    };
    const float middle = float(h) / 2;
    SDL_SetRenderDrawColor(renderer, 255, 176, 40, 255);
    line("LOADING", middle - 30 * dot);
    SDL_SetRenderDrawColor(renderer, 210, 210, 220, 255);
    for (size_t at = 0, row = 0; at < name.size() && row < 3; at += columns, ++row)  // long names wrap
        line(name.substr(at, columns), middle - 16 * dot + float(row) * 10 * dot);
    const SDL_FRect frame{float(w) * 0.15f, middle + 20 * dot, float(w) * 0.7f, 6 * dot};
    SDL_SetRenderDrawColor(renderer, 130, 130, 145, 255);
    SDL_RenderDrawRectF(renderer, &frame);
    const SDL_FRect done{frame.x, frame.y, frame.w * float(step) / (kSteps + 1), frame.h};
    SDL_SetRenderDrawColor(renderer, 255, 176, 40, 255);
    SDL_RenderFillRectF(renderer, &done);
    SDL_SetRenderDrawColor(renderer, 130, 130, 145, 255);
    line(stage, frame.y + 14 * dot);
    screen::end(renderer);
    SDL_RenderPresent(renderer);
}

// What the player set, remembered between runs. level is how far the table is
// zoomed in: the window's width decides, and zooming with
// the keys sets the width to match, up to that of the screen. In full screen
// the width is fixed, and the zoom sets how wide the black bars are.
struct Settings {
    float level = 1;       // 1 shows the whole table
    std::string file;      // where it is remembered; empty not to
    Uint32 settling = 0;   // until then, size changes are our own doing
    int sound = 10, music = 10;  // volumes, out of 10
    bool fullscreen = false, lighting = true, backglass = true, beside = false;
    int turn = 0;  // tate mode: degrees
    std::string controlsFile;  // where the chosen buttons are kept
    bool askControls = false;  // none chosen yet
    std::string table;  // the file name of the one last played

    void load() {
        if (char* folder = SDL_GetPrefPath("VXPinball", "VXPinball")) {
            file = std::string(folder) + "settings.txt";
            controlsFile = std::string(folder) + "controls.txt";
            SDL_free(folder);
        }
        fullscreen = true;  // unless the player left it
        askControls = !controlsFile.empty() && !fs::exists(controlsFile);
        if (FILE* f = file.empty() ? nullptr : std::fopen(file.c_str(), "r")) {
            char line[1024];
            while (std::fgets(line, sizeof line, f)) {
                std::string name(line, std::strcspn(line, "\r\n"));
                const size_t equals = name.find('=');
                if (equals == std::string::npos) continue;
                const std::string text = name.substr(equals + 1);
                const double value = std::atof(text.c_str());
                name.erase(equals);
                if (name == "zoom" && value >= 1 && value <= 20) level = float(value);
                else if (name == "sound" && value >= 0 && value <= 10) sound = int(value);
                else if (name == "music" && value >= 0 && value <= 10) music = int(value);
                else if (name == "fullscreen") fullscreen = value != 0;
                else if (name == "lighting") lighting = value != 0;
                else if (name == "backglass") backglass = value != 0;
                else if (name == "beside") beside = value != 0;
                else if (name == "turn" && (value == 90 || value == 270)) turn = int(value);
                else if (name == "table") table = text;
            }
            std::fclose(f);
        }
    }

    void save() const {
        FILE* f = file.empty() ? nullptr : std::fopen(file.c_str(), "w");
        if (!f) return;
        std::fprintf(f, "zoom=%.3f\nsound=%d\nmusic=%d\nfullscreen=%d\nlighting=%d\nbackglass=%d\nbeside=%d\nturn=%d\ntable=%s\n", double(level), sound, music,
                     int(fullscreen), int(lighting), int(backglass), int(beside), turn, table.c_str());
        std::fclose(f);
    }

#ifdef __PPU__
    static bool full(SDL_Window*) { return true; }  // the console has nothing else
#else
    static bool full(SDL_Window* window) { return SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN; }
#endif
    static bool fixed(SDL_Window* window) { return full(window) || (SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED); }

    static SDL_Rect screen(SDL_Window* window) {
        SDL_Rect usable{};
        SDL_GetDisplayUsableBounds(std::max(0, SDL_GetWindowDisplayIndex(window)), &usable);
        return usable;
    }

    // Takes the level from the window, after the player resized or maximised it.
    void read(SDL_Renderer* renderer, const View& view) {
        // In full screen the width is the screen's, whatever the settings.
        if (screen::turned || full(SDL_RenderGetWindow(renderer)) || SDL_GetTicks() < settling) return;
        int w = 0, h = 0;
        screen::size(renderer, &w, &h);
        level = (w - view.panelWidth(h)) / view.wholeWidth(h);
        if (level < 1.02f) level = 1;
    }

    // Makes the window as wide as the level asks for, if its width is ours to set.
    void fit(SDL_Renderer* renderer, const View& view) {
        SDL_Window* window = SDL_RenderGetWindow(renderer);
        settling = SDL_GetTicks() + 500;
        if (screen::turned || fixed(window)) return;
        int w = 0, h = 0, windowWidth = 0, windowHeight = 0;
        screen::size(renderer, &w, &h);
        SDL_GetWindowSize(window, &windowWidth, &windowHeight);
        // Window sizes and drawn pixels differ on a scaled desktop.
        const float pixels = windowWidth > 0 ? float(w) / windowWidth : 1;
        const SDL_Rect usable = screen(window);
        int left = 0, right = 0;
        SDL_GetWindowBordersSize(window, nullptr, &left, nullptr, &right);
        int wanted = int(std::lround((view.wholeWidth(h) * level + view.panelWidth(h)) / pixels));
        if (usable.w > 0) wanted = std::min(wanted, usable.w - left - right);
        if (wanted <= 0 || wanted == windowWidth) return;
        int x = 0, y = 0;
        SDL_GetWindowPosition(window, &x, &y);
        SDL_SetWindowSize(window, wanted, windowHeight);
        if (usable.w > 0)
            SDL_SetWindowPosition(window, std::clamp(x - (wanted - windowWidth) / 2, usable.x,
                                                     std::max(usable.x, usable.x + usable.w - wanted)), y);
    }

    void change(SDL_Renderer* renderer, const View& view, float factor) {
        SDL_Window* window = SDL_RenderGetWindow(renderer);
        int w = 0, h = 0, windowWidth = 0, windowHeight = 0;
        screen::size(renderer, &w, &h);
        SDL_GetWindowSize(window, &windowWidth, &windowHeight);
        const float pixels = windowWidth > 0 ? float(w) / windowWidth : 1;
        const float across = screen::turned || full(window) ? float(w) : screen(window).w * pixels;
        level = std::clamp(level * factor, 1.f, std::max(1.f, (across - view.panelWidth(h)) / view.wholeWidth(h)));
        if (level < 1.02f) level = 1;
        fit(renderer, view);
    }
};

// Alt+Enter switches between a window and the full screen.
bool fullscreenKey(const SDL_Event& e) {
    return e.type == SDL_KEYDOWN && (e.key.keysym.mod & KMOD_ALT) &&
           (e.key.keysym.sym == SDLK_RETURN || e.key.keysym.sym == SDLK_KP_ENTER);
}

void toggleFullscreen(SDL_Window* window, Settings& settings) {
    settings.fullscreen = !Settings::full(window);
    settings.settling = SDL_GetTicks() + 500;
    SDL_SetWindowFullscreen(window, settings.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
}

// A key or gamepad press as it means in a menu.
enum class Nav { None, Up, Down, Left, Right, Accept, Back, Start };

Nav navigation(const SDL_Event& e) {
    if (e.type == SDL_KEYDOWN) {
        switch (e.key.keysym.sym) {
            case SDLK_UP:
            case SDLK_LSHIFT: return Nav::Up;
            case SDLK_DOWN:
            case SDLK_RSHIFT: return Nav::Down;
            case SDLK_LEFT: return Nav::Left;
            case SDLK_RIGHT: return Nav::Right;
            case SDLK_RETURN:
            case SDLK_KP_ENTER:
            case SDLK_SPACE: return e.key.repeat ? Nav::None : Nav::Accept;
            case SDLK_ESCAPE: return e.key.repeat ? Nav::None : Nav::Back;
            default: return Nav::None;
        }
    }
    if (e.type != SDL_CONTROLLERBUTTONDOWN) return Nav::None;
    switch (e.cbutton.button) {
        case SDL_CONTROLLER_BUTTON_DPAD_UP:
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return Nav::Up;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return Nav::Down;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return Nav::Left;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return Nav::Right;
        case SDL_CONTROLLER_BUTTON_A: return Nav::Accept;
        case SDL_CONTROLLER_BUTTON_B: return Nav::Back;
        case SDL_CONTROLLER_BUTTON_START: return Nav::Start;
        default: return Nav::None;
    }
}

// Draws a titled list with one entry picked out, scrolled to keep it in view.
// Over a game it goes on a darkened strip.
void drawMenu(SDL_Renderer* renderer, const std::string& title, const std::vector<std::string>& entries, int selected,
              const std::string& footer, bool overGame) {
    int w = 0, h = 0;
    screen::size(renderer, &w, &h);
    if (overGame) {
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, 8, 8, 14, 215);
        const SDL_FRect all{0, 0, float(w), float(h)};
        SDL_RenderFillRectF(renderer, &all);
    } else {
        SDL_SetRenderDrawColor(renderer, 12, 12, 18, 255);
        SDL_RenderClear(renderer);
    }
    const float dot = std::max(2.f, std::floor(std::min(float(w) / 200, float(h) / 400)));
    const float row = 14 * dot;
    const size_t columns = std::max<size_t>(1, size_t((float(w) - 8 * dot) / (6 * dot)));
    const auto line = [&](const std::string& text, float y) {
        std::string shown = text.substr(0, columns);
        // Of a setting too long for the line, the name gives way to the value.
        const size_t value = text.rfind(": ");
        if (text.size() > columns && value != std::string::npos && text.size() - value < columns)
            shown = text.substr(0, columns - (text.size() - value)) + text.substr(value);
        drawText(renderer, shown, (float(w) - 6 * dot * float(shown.size())) / 2, y, dot);
    };
    SDL_SetRenderDrawColor(renderer, 255, 176, 40, 255);
    line(title, row);
    const int count = int(entries.size());
    const int rows = std::max(1, int(float(h) / row) - 6);
    const int first = std::clamp(selected - rows / 2, 0, std::max(0, count - rows));
    float y = 3 * row;
    for (int i = first; i < std::min(count, first + rows); ++i, y += row) {
        if (i == selected) {
            SDL_SetRenderDrawColor(renderer, 255, 176, 40, 255);
            const SDL_FRect back{2 * dot, y - 3 * dot, float(w) - 4 * dot, 13 * dot};
            SDL_RenderFillRectF(renderer, &back);
            SDL_SetRenderDrawColor(renderer, 12, 12, 18, 255);
        } else {
            SDL_SetRenderDrawColor(renderer, 210, 210, 220, 255);
        }
        line(entries[size_t(i)], y);
    }
    SDL_SetRenderDrawColor(renderer, 130, 130, 145, 255);
    line(footer, float(h) - row);
}

// Asks for a button or key for each action, once one is held to start; those of
// any controller, or the keyboard, then count. Escape, or holding a button or
// key, leaves things as they were, and Delete restores what the program came
// with. False if the window was closed.
bool setUpControls(SDL_Renderer* renderer, Settings& settings, Gamepads& pads, const std::string& screenshot = {}) {
    Setup setup;
    const auto finish = [&] {
        if (!settings.controlsFile.empty()) pads.controls.save(settings.controlsFile);
        settings.askControls = false;
        SDL_FlushEvents(SDL_KEYDOWN, SDL_KEYUP);
        SDL_FlushEvents(SDL_CONTROLLERAXISMOTION, SDL_CONTROLLERBUTTONUP);
        return true;
    };
    while (!setup.done()) {
        SDL_Event e;
        while (SDL_PollEvent(&e) && !setup.done()) {
            if (e.type == SDL_QUIT) return false;
            if (e.type == SDL_JOYDEVICEADDED) pads.translate(e);
            const bool key = e.type == SDL_KEYDOWN || e.type == SDL_KEYUP;
            if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) return finish();
            if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_DELETE) return pads.controls = {}, finish();
            if (key && !e.key.repeat)
                setup.input(Controls::key(e.key.keysym.sym), e.type == SDL_KEYDOWN, SDL_GetTicks());
            for (const auto& [source, down] : pads.read(e)) {
                logfile::line("setup: %s %c%d way %d %s, asking %s", source.device.c_str(), source.kind, source.index,
                              source.way, down ? "down" : "up", setup.joined.empty() ? "to start" : actions()[setup.at].name);
                setup.input(source, down, SDL_GetTicks());
            }
        }
        setup.tick(SDL_GetTicks());
        if (setup.leave) return finish();
        if (setup.done()) break;
        int w = 0, h = 0;
        screen::begin(renderer);
        screen::size(renderer, &w, &h);
        SDL_SetRenderDrawColor(renderer, 12, 12, 18, 255);
        SDL_RenderClear(renderer);
        const float dot = std::max(2.f, std::floor(std::min(float(w) / 200, float(h) / 400)));
        const auto line = [&](const std::string& text, float y) {
            drawText(renderer, text, (float(w) - 6 * dot * float(text.size())) / 2, y, dot);
        };
        const float middle = float(h) / 2;
        SDL_SetRenderDrawColor(renderer, 255, 176, 40, 255);
        line("SET UP CONTROLS", 14 * dot);
        if (setup.joined.empty()) {
            SDL_SetRenderDrawColor(renderer, 210, 210, 220, 255);
            line("HOLD A BUTTON OR KEY", middle - 30 * dot);
            line("TO START", middle - 16 * dot);
            const SDL_FRect frame{float(w) * 0.2f, middle + 6 * dot, float(w) * 0.6f, 6 * dot};
            SDL_SetRenderDrawColor(renderer, 130, 130, 145, 255);
            SDL_RenderDrawRectF(renderer, &frame);
            const SDL_FRect full{frame.x, frame.y, frame.w * setup.joining(SDL_GetTicks()), frame.h};
            SDL_SetRenderDrawColor(renderer, 255, 176, 40, 255);
            SDL_RenderFillRectF(renderer, &full);
        } else {
            const Action& action = actions()[setup.at];
            SDL_SetRenderDrawColor(renderer, 210, 210, 220, 255);
            line("PRESS A BUTTON OR KEY FOR", middle - 30 * dot);
            SDL_SetRenderDrawColor(renderer, 255, 176, 40, 255);
            line(action.name, middle - 12 * dot);
            SDL_SetRenderDrawColor(renderer, 130, 130, 145, 255);
            line(std::to_string(setup.at + 1) + " OF " + std::to_string(actions().size()), middle + 6 * dot);
            if (!action.needed) line("PRESS MENU TO SKIP IT", middle + 26 * dot);
            line("ANY CONTROLLER MAY BE USED", float(h) - 80 * dot);
            line("HOLD A BUTTON", float(h) - 60 * dot);
            line("TO LEAVE AS IT IS", float(h) - 46 * dot);
        }
        SDL_SetRenderDrawColor(renderer, 130, 130, 145, 255);
        line("ESC LEAVES AS IT IS", float(h) - 32 * dot);
        line("DEL RESTORES DEFAULTS", float(h) - 18 * dot);
        screen::end(renderer);
        if (!screenshot.empty()) return saveScreenshot(renderer, screenshot), false;
        SDL_RenderPresent(renderer);
        SDL_Delay(10);
    }
    pads.controls.take(setup.chosen);
    return finish();
}

// The pause menu's entries, in order.
enum Entry { Resume, Restart, ZoomEntry, FullScreen, Sound, Music, Lighting, BackglassEntry, DisplayEntry, Tate, OptionsEntry, ControlsEntry, Tables, Quit, Entries };

std::vector<std::string> pauseEntries(const Settings& s, bool fullscreen, bool hasBackglass, size_t tableOptions) {
    const std::string zoom = s.level > 1 ? std::to_string(int(std::lround(s.level * 100))) + "%" : "OFF";
    return {"RESUME",
            "RESTART TABLE",
            "ZOOM: " + zoom,
            std::string("FULL SCREEN: ") + (fullscreen ? "ON" : "OFF"),
            "SOUND: " + std::to_string(s.sound),
            "MUSIC: " + std::to_string(s.music),
            std::string("LIGHTING: ") + (s.lighting ? "ON" : "OFF"),
            std::string("BACKGLASS: ") + (!hasBackglass ? "NONE" : s.backglass ? "ON" : "OFF"),
            std::string("DISPLAY: ") + (s.beside ? "AT SIDE" : "ON TOP"),
            std::string("TATE: ") + (s.turn == 90 ? "RIGHT" : s.turn == 270 ? "LEFT" : "OFF"),
            tableOptions ? "TABLE OPTIONS" : "TABLE OPTIONS: NONE",
            "SET UP CONTROLS",
            "CHOOSE ANOTHER TABLE",
            "QUIT GAME"};
}

// The game key a keyboard key or gamepad button stands for, if any.
// The default key for an action gives way once the player chose another.
bool gameKey(const SDL_Event& e, Key& key, const Controls& controls) {
    if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) {
        SDL_GameControllerButton stands = SDL_CONTROLLER_BUTTON_INVALID;
        switch (e.key.keysym.sym) {
            case SDLK_LSHIFT: stands = SDL_CONTROLLER_BUTTON_LEFTSHOULDER; break;
            case SDLK_RSHIFT: stands = SDL_CONTROLLER_BUTTON_RIGHTSHOULDER; break;
            case SDLK_RETURN:
            case SDLK_SPACE:
            case SDLK_DOWN: stands = SDL_CONTROLLER_BUTTON_A; break;
            case SDLK_LCTRL: stands = SDL_CONTROLLER_BUTTON_LEFTSTICK; break;
            case SDLK_RCTRL: stands = SDL_CONTROLLER_BUTTON_RIGHTSTICK; break;
            case SDLK_z: stands = SDL_CONTROLLER_BUTTON_DPAD_LEFT; break;
            case SDLK_SLASH: stands = SDL_CONTROLLER_BUTTON_DPAD_RIGHT; break;
            case SDLK_UP: stands = SDL_CONTROLLER_BUTTON_DPAD_UP; break;
            case SDLK_KP_1:
            case SDLK_1: stands = SDL_CONTROLLER_BUTTON_Y; break;
            case SDLK_KP_5:
            case SDLK_5: stands = SDL_CONTROLLER_BUTTON_X; break;
            default: break;
        }
        if (controls.hasKey(stands)) return false;
        switch (e.key.keysym.sym) {
            case SDLK_LSHIFT: key = Key::LeftFlipper; return true;
            case SDLK_RSHIFT: key = Key::RightFlipper; return true;
            case SDLK_RETURN:
            case SDLK_SPACE:
            case SDLK_DOWN: key = Key::Plunger; return true;
            case SDLK_7: key = Key::ServiceCancel; return true;
            case SDLK_8: key = Key::ServiceDown; return true;
            case SDLK_9: key = Key::ServiceUp; return true;
            case SDLK_0: key = Key::ServiceEnter; return true;
            case SDLK_END: key = Key::CoinDoor; return true;
            case SDLK_LCTRL: key = Key::LeftMagna; return true;
            case SDLK_RCTRL: key = Key::RightMagna; return true;
            case SDLK_z: key = Key::LeftNudge; return true;
            case SDLK_SLASH: key = Key::RightNudge; return true;
            case SDLK_UP: key = Key::CenterNudge; return true;
            case SDLK_KP_1:
            case SDLK_1: key = Key::Start; return true;
            case SDLK_KP_5:
            case SDLK_5: key = Key::Coin; return true;
            default: return false;
        }
    }
    if (e.type != SDL_CONTROLLERBUTTONDOWN && e.type != SDL_CONTROLLERBUTTONUP) return false;
    switch (e.cbutton.button) {
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: key = Key::LeftFlipper; return true;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: key = Key::RightFlipper; return true;
        case SDL_CONTROLLER_BUTTON_LEFTSTICK: key = Key::LeftMagna; return true;  // the triggers too
        case SDL_CONTROLLER_BUTTON_RIGHTSTICK: key = Key::RightMagna; return true;
        case SDL_CONTROLLER_BUTTON_A:
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: key = Key::Plunger; return true;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: key = Key::LeftNudge; return true;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: key = Key::RightNudge; return true;
        case SDL_CONTROLLER_BUTTON_DPAD_UP: key = Key::CenterNudge; return true;
        case SDL_CONTROLLER_BUTTON_Y: key = Key::Start; return true;
        case SDL_CONTROLLER_BUTTON_X: key = Key::Coin; return true;
        default: return false;
    }
}

// Plays until the window is closed (false) or another table is asked for (true).
bool play(SDL_Renderer* renderer, const Table& table, const fs::path& file, const std::string& name,
          const Options& options,
          Settings& settings, Gamepads& pads) {
    loading(renderer, name, "PREPARING GRAPHICS", 2);
    View view(renderer, table);
    if (options.unlit || !settings.lighting) view.toggleLighting();
    Backglass glass;
    std::unique_ptr<BackglassView> panel;
    const std::string glassFile = findBackglass(file.string());
    if (!glassFile.empty() && loadBackglass(glassFile, glass)) panel = std::make_unique<BackglassView>(renderer, glass);
    if (panel && panel->aspect() <= 0) panel.reset();
    const bool hasGlass = panel != nullptr;
    if (settings.backglass) view.showBackglass(panel.get());
    view.setSideDisplay(settings.beside);
    std::unique_ptr<Audio> audio;
    if (!options.mute && options.screenshot.empty()) audio = std::make_unique<Audio>(table, view.tight());
    loading(renderer, name, "STARTING TABLE SCRIPT", 3);
    if (audio) audio->setVolume(settings.sound / 10.f, settings.music / 10.f);
    const std::string saveFile = options.saves.empty() ? std::string() : options.saves + name + ".sav";
    auto game = std::make_unique<Game>(table, options.useScript, saveFile, hasGlass);
    view.showMatrix(game->romRunning());
    auto restart = [&] {
        if (audio) audio->stop();
        loading(renderer, name, "RESTARTING TABLE", 2);
        const Uint64 since = SDL_GetTicks64();
        game.reset();  // it saves as it goes, and the new one reads that
        game = std::make_unique<Game>(table, options.useScript, saveFile, hasGlass);
        view.showMatrix(game->romRunning());
        view.invalidate();
        // Long enough to be read, on a table that restarts in a blink.
        const Uint64 shown = SDL_GetTicks64() - since;
        if (shown < 700) SDL_Delay(Uint32(700 - shown));
    };
    Moment moment;
    Runner runner;
    const Uint64 frequency = SDL_GetPerformanceFrequency();
    Uint64 last = SDL_GetPerformanceCounter();
    double pending = 0;
    if (options.started) {
        const auto run = [&](int ms) {
            for (int i = 0; i < ms; ++i) {
                game->step();
                if (game->romRunning()) SDL_Delay(1);  // the machine runs in real time
            }
        };
        run(game->romRunning() ? 6000 : 1000);  // a ROM takes a while to start
        for (const Key k : {Key::Coin, Key::Start}) {
            game->key(k, true);
            run(100);
            game->key(k, false);
            run(1500);
        }
    }
    for (int i = 0; i < options.warmup; ++i) {
        game->step();
        if (game->romRunning()) SDL_Delay(1);
    }
    // A remembered zoom sets the window's width; otherwise the width sets the settings.
    if (settings.file.empty()) settings.read(renderer, view);
    else settings.fit(renderer, view);
    logfile::line("table ready%s", game->romRunning() ? ", ROM running" : "");
    logfile::stage = "playing " + name;
    Uint64 reported = SDL_GetTicks64(), began = reported;
    int frames = 0;
    Uint64 inGame = 0, inDraw = 0, inShow = 0;  // where the frames' time goes
    bool outlines = false;
    bool enterTaken = false;  // Enter went to Alt+Enter, so its release does too
    bool zooming[2] = {false, false};  // Down and Up, while used to zoom
    bool paused = options.paused;
    int entry = Resume;
    int optionRow = options.tableOptions ? 0 : -1;  // in the table's options, when open
    std::set<Key> held;  // game keys that are down
    SDL_Window* const window = SDL_RenderGetWindow(renderer);
    const auto press = [&](Key key, bool down) {
        game->key(key, down);
        if (down) held.insert(key);
        else held.erase(key);
    };
    const auto pause = [&](bool on) {
        paused = on;
        entry = Resume;
        optionRow = -1;
        if (audio) audio->pause(on);
        game->pause(on);
        if (on) {
            for (const Key k : {Key::LeftFlipper, Key::RightFlipper}) press(k, false);
        } else {  // releases were not heard while the menu was up
            for (const Key k : std::set<Key>(held)) press(k, false);
            settings.save();
        }
    };
    const auto flipFullscreen = [&] {
        const bool leaving = Settings::full(window);
        toggleFullscreen(window, settings);
        if (leaving) settings.fit(renderer, view);
    };
    const auto flipBackglass = [&] {
        if (!hasGlass) return;
        settings.backglass = !settings.backglass;
        view.showBackglass(settings.backglass ? panel.get() : nullptr);
        settings.fit(renderer, view);
    };
    if (paused && audio) audio->pause(true);
    while (true) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) return false;
            if (!pads.translate(e)) continue;
            if (e.type == SDL_CONTROLLERDEVICEREMOVED && !paused) pause(true);
            if (e.type == SDL_RENDER_TARGETS_RESET) view.invalidate();
            if (e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) settings.read(renderer, view);
            if (fullscreenKey(e)) {
                if (!e.key.repeat) flipFullscreen();
                enterTaken = true;
                continue;
            }
            if (e.type == SDL_KEYUP && enterTaken &&
                (e.key.keysym.sym == SDLK_RETURN || e.key.keysym.sym == SDLK_KP_ENTER)) {
                enterTaken = false;
                continue;
            }
            if (paused) {
                const Nav nav = navigation(e);
                const int step = nav == Nav::Left ? -1 : nav == Nav::Right || nav == Nav::Accept ? 1 : 0;
                if (optionRow >= 0) {
                    const int rows = int(game->options().size()) + 1;  // and BACK
                    if (nav == Nav::Start) pause(false);
                    else if (nav == Nav::Back || (nav == Nav::Accept && optionRow == rows - 1)) optionRow = -1;
                    else if (nav == Nav::Up) optionRow = (optionRow + rows - 1) % rows;
                    else if (nav == Nav::Down) optionRow = (optionRow + 1) % rows;
                    else if (step) game->changeOption(size_t(optionRow), step);
                } else if (nav == Nav::Back || nav == Nav::Start) pause(false);
                else if (nav == Nav::Up) entry = (entry + Entries - 1) % Entries;
                else if (nav == Nav::Down) entry = (entry + 1) % Entries;
                else if (entry == Resume && nav == Nav::Accept) pause(false);
                else if (entry == Restart && nav == Nav::Accept) restart(), held.clear(), pause(false);
                else if (entry == ZoomEntry && step) {
                    // Accept goes round: further in, then from the closest back to none.
                    const float before = settings.level;
                    settings.change(renderer, view, step > 0 ? 1.15f : 1 / 1.15f);
                    if (nav == Nav::Accept && settings.level <= before) settings.change(renderer, view, 0);
                } else if (entry == FullScreen && step) flipFullscreen();
                else if ((entry == Sound || entry == Music) && step) {
                    int& level = entry == Sound ? settings.sound : settings.music;
                    level = nav == Nav::Accept ? (level + 1) % 11 : std::clamp(level + step, 0, 10);
                    if (audio) audio->setVolume(settings.sound / 10.f, settings.music / 10.f);
                } else if (entry == Lighting && step) {
                    settings.lighting = !settings.lighting;
                    view.toggleLighting();
                } else if (entry == BackglassEntry && step) {
                    flipBackglass();
                } else if (entry == DisplayEntry && step) {
                    settings.beside = !settings.beside;
                    view.setSideDisplay(settings.beside);
                    settings.fit(renderer, view);
                } else if (entry == Tate && step) {
                    // Off, right, left and round again.
                    constexpr int kTurns[] = {0, 90, 270};
                    const int now = settings.turn == 90 ? 1 : settings.turn == 270 ? 2 : 0;
                    settings.turn = screen::turned = kTurns[(now + step + 3) % 3];
                    settings.fit(renderer, view);
                } else if (entry == OptionsEntry && nav == Nav::Accept) {
                    if (!game->options().empty()) optionRow = 0;
                } else if (entry == ControlsEntry && nav == Nav::Accept) {
                    if (!setUpControls(renderer, settings, pads)) return false;
                } else if (entry == Quit && nav == Nav::Accept) {
                    settings.save();
                    return false;
                } else if (entry == Tables && nav == Nav::Accept) {
                    settings.save();
                    return true;
                }
                continue;
            }
            // Holding V, or Select on a gamepad, turns Up and Down into zoom in
            // and out. The game hears neither their press nor their release, or
            // the plunger would fire.
            const bool pad = e.type == SDL_CONTROLLERBUTTONDOWN || e.type == SDL_CONTROLLERBUTTONUP;
            if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP || pad) {
                const bool up = pad ? e.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_UP : e.key.keysym.sym == SDLK_UP;
                const bool arrow = up || (pad ? e.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_DOWN
                                              : e.key.keysym.sym == SDLK_DOWN);
                const bool down = e.type == SDL_KEYDOWN || e.type == SDL_CONTROLLERBUTTONDOWN;
                const bool holding =
                    pad ? pads.held(SDL_CONTROLLER_BUTTON_BACK) ||
                              (!Gamepads::ours(e) &&
                               SDL_GameControllerGetButton(SDL_GameControllerFromInstanceID(e.cbutton.which),
                                                           SDL_CONTROLLER_BUTTON_BACK) != 0)
                        : SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_V] != 0;
                if (arrow && down && holding) {
                    zooming[up] = true;
                    settings.change(renderer, view, up ? 1.15f : 1 / 1.15f);
                    continue;
                }
                if (arrow && !down && zooming[up]) {
                    zooming[up] = false;
                    continue;
                }
            }
            if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE && !e.key.repeat) pause(true);
            else if (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == SDL_CONTROLLER_BUTTON_START) pause(true);
            if (paused || (e.type == SDL_KEYDOWN && e.key.repeat)) continue;
            if (e.type == SDL_KEYDOWN) {
                if (e.key.keysym.sym == SDLK_o) outlines = !outlines;
                else if (e.key.keysym.sym == SDLK_l) settings.lighting = !settings.lighting, view.toggleLighting();
                else if (e.key.keysym.sym == SDLK_r) restart(), held.clear();
                else if (e.key.keysym.sym == SDLK_b) flipBackglass();
            }
            Key key;
            if (!gameKey(e, key, pads.controls)) continue;
            const bool down = e.type == SDL_KEYDOWN || e.type == SDL_CONTROLLERBUTTONDOWN;
            if (down && game->over() && (key == Key::Start || key == Key::Plunger)) restart(), held.clear();  // play again
            else if (down || held.count(key)) press(key, down);
        }

        // Fixed 1 ms steps; after a stall, drop time instead of fast-forwarding.
        const Uint64 now = SDL_GetPerformanceCounter();
        // Up to a tenth of a second is made up, so that a slow machine still plays
        // at the right speed down to 10 frames a second.
        pending = std::min(pending + double(now - last) / double(frequency), 0.1);
        last = now;
        if (paused) pending = 0;
        // What is drawn is the game as it stands now; it goes on meanwhile.
        const auto sounds = game->takeSounds();
        if (audio) {
            audio->play(sounds);
            if (audio->musicEnded()) game->musicEnded();
        }
        view.setZoom(settings.level);
        screen::begin(renderer);
        const Uint64 drawing = SDL_GetPerformanceCounter();
        moment.capture(*game, table);
        int steps = 0;
        for (; pending >= Physics::kStep; pending -= Physics::kStep) ++steps;
        if (!paused) game->frame();
        runner.start(*game, steps);
        view.draw(moment, outlines);
        SDL_RenderFlush(renderer);
        inDraw += SDL_GetPerformanceCounter() - drawing;
        inGame += runner.wait();
        // How it runs: often at first, when trouble shows, then now and then.
        ++frames;
        const Uint64 running = SDL_GetTicks64();
        if (running - reported >= (running - began < 60000 ? 2000u : 30000u)) {
            const auto each = [&](Uint64 spent) { return double(spent) * 1000 / double(frequency) / frames; };
            logfile::line("%.1f frames a second; ms a frame: game %.1f, drawing %.1f, showing %.1f; zoom %.0f%%",
                          frames * 1000.0 / double(running - reported), each(inGame), each(inDraw), each(inShow),
                          double(settings.level) * 100);
            reported = running;
            frames = 0;
            inGame = inDraw = inShow = 0;
        }
        if (paused && optionRow < 0)
            drawMenu(renderer, "PAUSED", pauseEntries(settings, Settings::full(window), hasGlass, game->options().size()), entry,
                     "UP/DOWN  LEFT/RIGHT  ENTER  ESC", true);
        if (paused && optionRow >= 0) {
            std::vector<std::string> rows;
            for (const TableOption& o : game->options()) rows.push_back(o.name + ": " + o.shown());
            rows.push_back("BACK");
            drawMenu(renderer, "TABLE OPTIONS", rows, optionRow, "LEFT/RIGHT CHANGES  ESC BACK", true);
        }
        const Uint64 showing = SDL_GetPerformanceCounter();
        screen::end(renderer);
        if (!options.screenshot.empty()) {
            saveScreenshot(renderer, options.screenshot);
            return false;
        }
        SDL_RenderPresent(renderer);
        inShow += SDL_GetPerformanceCounter() - showing;
    }
}

std::vector<fs::path> findTables(const fs::path& folder) {
    std::vector<fs::path> found;
    std::error_code error;
    for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        std::string extension = it->path().extension().string();
        for (char& c : extension) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (extension == ".vpx" && it->is_regular_file(error)) found.push_back(it->path());
    }
    std::sort(found.begin(), found.end());
    return found;
}

// Says why the program started again, and waits to be told it was read. The
// guard cannot say it itself: with no memory left, drawing may freeze the
// machine, so it leaves at once and this is shown by the next start.
void warnMemory(SDL_Renderer* renderer, const std::string& doing, Gamepads& pads) {
    const std::vector<std::string> lines{"THAT TABLE NEEDS MORE",
                                         "MEMORY THAN IS FREE.",
                                         "",
                                         "IT WAS CLOSED TO KEEP",
                                         "THE SYSTEM RUNNING.",
                                         "",
                                         "STOPPED WHILE:",
                                         doing};
    const Uint32 shown = SDL_GetTicks();
    while (true) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) return;
            const bool pressed = (e.type == SDL_KEYDOWN && !e.key.repeat) || e.type == SDL_JOYBUTTONDOWN ||
                                 (e.type == SDL_JOYHATMOTION && e.jhat.value != SDL_HAT_CENTERED);
            pads.translate(e);  // opens controllers as they are found
            // Not one held since before there was anything to read.
            if (pressed && SDL_GetTicks() - shown > 500) return;
        }
        screen::begin(renderer);
        drawMenu(renderer, "NOT ENOUGH MEMORY", lines, -1, "PRESS ANY BUTTON", false);
        screen::end(renderer);
        SDL_RenderPresent(renderer);
        SDL_Delay(20);
    }
}

// The table chooser. Returns the chosen index, or -1 to quit.
int choose(SDL_Renderer* renderer, const std::vector<fs::path>& tables, int selected, const std::string& message,
           const Options& options, Settings& settings, Gamepads& pads) {
    std::vector<std::string> entries;
    for (const fs::path& table : tables) entries.push_back(table.stem().string());
    entries.push_back("SET UP CONTROLS");
    entries.push_back("QUIT GAME");
    const int count = int(entries.size()), quit = count - 1, controls = count - 2;
    selected = std::clamp(selected, 0, quit);
    while (true) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) return -1;
            if (!pads.translate(e)) continue;
            if (fullscreenKey(e)) {
                if (!e.key.repeat) toggleFullscreen(SDL_RenderGetWindow(renderer), settings);
                continue;
            }
            switch (navigation(e)) {
                case Nav::Back:  // a stray button must not close the game
                    if (e.type == SDL_KEYDOWN) return -1;
                    break;
                case Nav::Up: selected = (selected + count - 1) % count; break;
                case Nav::Down: selected = (selected + 1) % count; break;
                case Nav::Accept:
                case Nav::Start:
                    if (selected != controls) return selected == quit ? -1 : selected;
                    if (!setUpControls(renderer, settings, pads)) return -1;
                    break;
                default: break;
            }
        }
        screen::begin(renderer);
        drawMenu(renderer, "VXPINBALL", entries, selected,
                 !message.empty() ? message : tables.empty() ? "NO .VPX FILES FOUND" : "UP/DOWN  ENTER  ESC", false);
        screen::end(renderer);
        if (!options.screenshot.empty()) {
            saveScreenshot(renderer, options.screenshot);
            return -1;
        }
        SDL_RenderPresent(renderer);
    }
}
}  // namespace

int main(int argc, char** argv) {
    std::string path;
    Options options;
    bool fullscreen = false, info = false;
    int width = 450, height = 1000;
    bool sized = false;
#ifdef __PPU__
    std::vector<std::string> given = ps3::arguments(argc, argv);
    std::vector<char*> pointers;
    for (std::string& a : given) pointers.push_back(&a[0]);
    argc = int(pointers.size());
    argv = pointers.data();
#endif
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--fullscreen")) fullscreen = true;
        else if (!std::strcmp(argv[i], "--info")) info = true;
        else if (!std::strcmp(argv[i], "--noscript")) options.useScript = false;
        else if (!std::strcmp(argv[i], "--mute")) options.mute = true;
        else if (!std::strcmp(argv[i], "--unlit")) options.unlit = true;
        else if (!std::strcmp(argv[i], "--started")) options.started = true;  // for screenshots of a game
        else if (!std::strcmp(argv[i], "--paused")) options.paused = true;    // likewise
        else if (!std::strcmp(argv[i], "--side")) options.beside = true;      // display beside the table
        else if (!std::strcmp(argv[i], "--setup")) options.setup = true;
        else if (!std::strcmp(argv[i], "--options")) options.paused = options.tableOptions = true;
        else if (!std::strcmp(argv[i], "--rotate") && i + 1 < argc) options.turn = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--screenshot") && i + 1 < argc) options.screenshot = argv[++i];
        else if (!std::strcmp(argv[i], "--size") && i + 1 < argc) sized = std::sscanf(argv[++i], "%dx%d", &width, &height) == 2;
        else if (!std::strcmp(argv[i], "--after") && i + 1 < argc) options.warmup = std::atoi(argv[++i]);
        else if (argv[i][0] == '-') {
            std::fprintf(stderr, "usage: %s [--fullscreen] [--info] [--noscript] [--mute] [--unlit] [--started] [--paused] [--side] [--rotate 90|270] [--screenshot out.bmp] [--after ms] [--size WxH] [table.vpx | folder]\n", argv[0]);
            return 2;
        } else path = argv[i];
    }

    std::error_code error;
#ifdef _WIN32
    // Started without a table, from a shortcut perhaps: the folders beside the
    // program are meant.
    if (path.empty()) {
        if (char* base = SDL_GetBasePath()) {
            fs::current_path(base, error);
            SDL_free(base);
        }
    }
#endif
#ifdef __PPU__
    if (path.empty()) path = ps3::tables();
#endif
    const bool menu = path.empty() || fs::is_directory(path, error);
    std::vector<fs::path> tables;
    if (menu) tables = findTables(path.empty() ? "tables" : path);
    else tables = {path};

    auto load = [](const fs::path& file, Table& table) -> std::string {
        try {
            table = loadTable(file.string());
        } catch (const std::exception& e) {
            std::fprintf(stderr, "error: %s\n", e.what());
            return e.what();
        }
        std::printf("%s: %.0fx%.0f, %u items, script %u bytes, playfield '%s' %u bytes\n",
                    file.filename().c_str(), table.right - table.left, table.bottom - table.top, unsigned(table.items.size()),
                    unsigned(table.script.size()), table.playfieldImage.c_str(), unsigned(table.playfield.size()));
        std::fflush(stdout);
        return {};
    };
    Table single;
    if (!menu && info) return load(path, single).empty() ? 0 : 1;

#ifdef __PPU__
    // The screen is set up by our own renderer, and SDL's video is left alone.
    if (SDL_Init(SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window* const window = nullptr;
    SDL_Renderer* renderer = ps3CreateRenderer();
    if (!renderer) {
        std::fprintf(stderr, "screen: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
#else
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return 1;
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    SDL_ShowCursor(SDL_DISABLE);  // nothing here is pointed at
    SDL_Window* window = SDL_CreateWindow("VXPinball", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width,
                                          height, fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : SDL_WINDOW_RESIZABLE);
    SDL_Renderer* renderer = window ? SDL_CreateRenderer(window, -1, SDL_RENDERER_PRESENTVSYNC) : nullptr;
    if (!renderer) {
        std::fprintf(stderr, "SDL: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

#endif

    int status = 0;
    Settings settings;
    Gamepads pads;
    // A size given on the command line, or a screenshot, decides the zoom itself.
    if (!sized && options.screenshot.empty()) settings.load();
    if (!settings.controlsFile.empty()) pads.controls.load(settings.controlsFile);
    if (options.beside) settings.beside = true;
    if (options.turn == 0 || options.turn == 90 || options.turn == 270) settings.turn = options.turn;
    screen::turned = settings.turn;
    if (options.screenshot.empty()) {
        if (char* folder = SDL_GetPrefPath("VXPinball", "VXPinball")) {
            const fs::path saves = fs::path(folder) / "saves";
            SDL_free(folder);
            if (fs::create_directories(saves, error) || fs::is_directory(saves, error))
                options.saves = saves.string() + "/";
        }
    }
    // ROM files are the player's to supply, in a roms folder. What the machines
    // remember goes with the other saves.
    {
        fs::path state = options.saves.empty() ? fs::temp_directory_path(error) / "vxpinball-pinmame"
                                               : fs::path(options.saves) / "pinmame";
        fs::create_directories(state, error);
        fs::path roms = "roms";
        if (char* base = SDL_GetBasePath()) {
            for (const fs::path& next : {fs::path(base) / "roms", fs::path(base) / ".." / "roms"})
                if (!fs::is_directory(roms, error)) roms = next;
            SDL_free(base);
        }
        if (fs::is_directory(roms, error)) rom::configure(fs::absolute(roms, error).string(), state.string());
    }
    int selected = 0;
    for (size_t i = 0; i < tables.size(); ++i)
        if (tables[i].filename() == settings.table) selected = int(i);
    if (settings.fullscreen) SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN_DESKTOP);
    settings.fullscreen = settings.fullscreen || fullscreen;
    std::string message;
    if (options.screenshot.empty()) {
        if (char* folder = SDL_GetPrefPath("VXPinball", "VXPinball")) {
            logfile::open(folder);
            SDL_free(folder);
        }
        const std::string failure = logfile::lastFailure();
        if (!failure.empty()) {
            message = "NOT ENOUGH MEMORY FOR THAT TABLE";
            warnMemory(renderer, failure, pads);
        }
        SDL_RendererInfo info{};
        SDL_GetRendererInfo(renderer, &info);
        int w = 0, h = 0;
        SDL_GetRendererOutputSize(renderer, &w, &h);
        logfile::line("video %s, renderer %s, %dx%d, textures to %dx%d, %d joysticks", SDL_GetCurrentVideoDriver(),
                      info.name, w, h, info.max_texture_width, info.max_texture_height, SDL_NumJoysticks());
    }
    bool again = true;
    if (options.setup) {
        setUpControls(renderer, settings, pads, options.screenshot);
        again = !options.screenshot.empty() ? false : again;
        if (!options.screenshot.empty()) tables.clear();
    }
    // The first time, ask what does what.
    SDL_PumpEvents();
    if (again && settings.askControls) {
        for (SDL_Event e; SDL_PollEvent(&e);) pads.translate(e);  // take the joysticks up
        again = setUpControls(renderer, settings, pads);
    }
    if (again && !menu) {  // straight into the table; its folder is the menu after it
        const std::string name = fs::path(path).stem().string();
        loading(renderer, name, "READING TABLE", 1);
        if (load(path, single).empty()) {
            again = play(renderer, single, path, name, options, settings, pads);
            const fs::path folder = fs::path(path).parent_path();
            tables = findTables(folder.empty() ? "." : folder);
            for (size_t i = 0; i < tables.size(); ++i)
                if (tables[i].filename() == fs::path(path).filename()) selected = int(i);
        } else {
            again = false;
            status = 1;
        }
    }
    while (again) {
        const int chosen = choose(renderer, tables, selected, message, options, settings, pads);
        if (chosen < 0) break;
        selected = chosen;
        settings.table = tables[size_t(chosen)].filename().string();
        settings.save();
        Table table;
        const std::string name = tables[size_t(chosen)].stem().string();
        loading(renderer, name, "READING TABLE", 1);
        message = load(tables[size_t(chosen)], table);
        if (message.empty()) again = play(renderer, table, tables[size_t(chosen)], name, options, settings, pads);
    }
    logfile::line("leaving normally");
    settings.save();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return status;
}
