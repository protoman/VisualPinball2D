// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
#pragma once
#include <array>
#include <vector>
#include <SDL.h>
#include <map>
#include <memory>
#include <string>
#include "backglass.hpp"
#include "dmd.hpp"
#include "game.hpp"
#include "moment.hpp"
#include "scene.hpp"
#include "table.hpp"

// Draws a table from above, tilted a little towards the player, fitted into the
// renderer's output. Zoomed in, the picture is larger than the output can hold
// and a camera follows the ball.
class View {
public:
    View(SDL_Renderer* renderer, const Table& table);
    ~View();
    View(const View&) = delete;
    View& operator=(const View&) = delete;
    void draw(Game& game, bool outlines);
    // The same from a copy, while the game runs elsewhere.
    void draw(const Moment& moment, bool outlines);
    // 1 shows the whole table.
    void setZoom(float zoom) { zoom_ = zoom; }
    // The width that shows the whole table in an output of this height.
    float wholeWidth(int height) const;
    // A backglass goes beside the table, on the right, where there is room.
    void showBackglass(BackglassView* panel) { panel_ = panel; }
    float panelWidth(int height) const;  // what it would like to take
    // Puts the score or machine's display beside the table too, above the
    // backglass, so that the table gets the whole height.
    void setSideDisplay(bool on) { beside_ = on; }
    bool tight() const { return tight_; }  // the table is loaded at lower quality
    void toggleLighting() { lighting_ = !lighting_; }
    void invalidate() { layerWidth_ = 0, lamps_.clear(); }  // the renderer lost its render targets
    // Makes room above the table for a ROM machine's display.
    void showMatrix(bool on) { matrix_ = on; }

private:
    Moment moment_;
    bool matrix_ = false;
    bool loaded_ = false;  // the table's pictures have been read
    bool tight_ = false;
    int sizeFor(const std::string& name, bool sharp) const;
    bool wontFit(const std::map<std::string, bool>& needed) const;
    std::map<int, std::vector<Vec2>> outlines_;  // of the lamps
    std::vector<bool> raised_;                   // lamps up over the covers
    std::vector<SDL_Vertex> patches_;            // light waiting to be drawn
    std::vector<int> patchIndices_;
    void drawPatches();
    void submit(SDL_Texture* texture, const SDL_Vertex* v, int count, const int* indices, int used);
    void drawBatch();
    bool batching_ = false;
    SDL_Texture* batchTexture_ = nullptr;
    std::vector<SDL_Vertex> batch_;
    std::vector<int> batchIndices_;
    bool coarse_ = false;  // lamps of fewer points, on a small machine
    std::vector<Vec2> round(Vec2 c, float r) const;
    static void thin(std::vector<Vec2>& outline);
    unsigned lightTurn_ = 0;
    int screenShown_ = 0;  // the script's display: 1 segments, 2 pictures
    std::unique_ptr<DmdView> dmd_;
    bool beside_ = false;
    BackglassView* panel_ = nullptr;
    std::vector<uint8_t> dots_;  // the display, brightness per dot
    int dotsWide_ = 0, dotsHigh_ = 0;
    unsigned dotsFrame_ = 0;
    float barHeight(int height) const;
    void shake(const Moment& game, const SDL_FRect& area);
    void cover(const Moment& game, const Ball& ball);
    void dotMatrix(float width, float height);
    float tableHeight() const;  // as drawn, in table units
    void follow(const Moment::Stage& physics, float seen);
    void scoreBar(const std::vector<std::string>& lines, float width, float height);
    SDL_FPoint map(Vec2 v) const { return map(v, height_); }
    SDL_FPoint map(Vec2 v, float height) const;
    float height_ = 0;  // of what is being drawn by hand
    void lines(const std::vector<Vec2>& v);
    void circle(Vec2 c, float r);
    void item(const Item& it);
    void radial(Vec2 centre, const std::vector<Vec2>& rim, SDL_Color inner, SDL_Color outer);
    void makeLight(const Moment& game, const SDL_FRect& area);
    void occupy(const Moment& game);
    void copyAbove(const SDL_FRect& area);
    static constexpr int kTilesAcross = 8, kTilesDown = 16;
    std::vector<bool> used_;       // tiles of the upper layer with something in them
    std::vector<uint32_t> lamps_;  // what the light map was made from
    void glows(const Moment& game, bool high);
    bool raised(const Item& item) const;
    void rod(float x, float top, float bottom, float half, SDL_Color base);
    void drawPlunger(const Moment::Stage& physics, Uint8 alpha, float held);
    void disc(Vec2 c, float r, SDL_Color color);
    // The ball: polished steel, which mirrors the colours around it.
    void makeChrome();
    void chrome(const Ball& ball, Uint8 alpha);
    SDL_Color around(Vec2 at) const;  // the playfield's colour there
    SDL_Texture* chrome_ = nullptr;
    std::vector<SDL_Color> surroundings_;  // the playfield picture, very small
    void quad(Vec2 a, Vec2 b, Vec2 c, Vec2 d, SDL_Color color);
    void fill(const std::vector<Vec2>& convex, SDL_Color color);  // with smoothed edges
    // The edges of a shape that nothing else shares: ends, and a corner inside.
    static std::vector<std::array<int, 3>> outline(const std::vector<SDL_Vertex>& v, const std::vector<int>& indices);
    void feather(const std::vector<SDL_Vertex>& v, const std::vector<std::array<int, 3>>& edges, SDL_Texture* texture);

    SDL_Renderer* renderer_;
    const Table& table_;
    SDL_Texture* playfield_ = nullptr;
    void render(const Shape& shape, bool smooth = false, float turn = 0, Vec2 pivot = {},
                const std::string* image = nullptr);
    SDL_Texture* texture(const std::string& name, bool sharp = false);
    void measure();
    void cacheLayers(const Moment& game, int width, int height);
    bool cached(const Moment& game, const Shape& shape) const;
    std::vector<Shape> scene_;
    // Parts the script moves, shows, hides or fades, and gates and spinners as
    // they swing, stay part of the cached artwork: the patch around each is
    // painted again, in the table's own order, so that what covers it still does.
    void follow(const Moment& game);
    void paint(const Moment& game, int layer, const SDL_FRect* patch);
    void repaint(const Moment& game);
    SDL_FRect bounds(const Shape& shape) const;  // as projected, at scale 1
    Shape swung(const Shape& shape, float degrees) const;
    Shape within(const Shape& shape, const SDL_FRect& patch) const;
    // How each part is drawn in the cache.
    struct Drawn { bool visible = true; std::string image; int opacity = -1, glow = 0; unsigned moves = 0; uint32_t color = 0xffffff; };
    std::vector<Drawn> drawn_;
    std::vector<bool> shaped_;        // parts that have artwork
    std::vector<Shape> flashes_;
    void flash(const Moment& game, bool high);  // those below the covers, or above
    std::map<int, float> swings_;     // the angle each gate is drawn at
    std::vector<SDL_FRect> stale_;    // patches to paint again
    float super_ = 1;                 // of the cached layers over the screen
    Uint64 nextPaint_ = 0;            // when moved parts are next brought up to date
    std::map<std::string, int> wanted_;  // the size to load a picture at
    std::map<std::string, SDL_Texture*> textures_;
    // Fixed artwork below and above the ball, and all of it that is higher than
    // a ball on the playfield, to be laid over one.
    SDL_Texture* layers_[3] = {nullptr, nullptr, nullptr};
    SDL_Texture* patch_ = nullptr;  // what goes back over a ball
    int patchSide_ = 0;
    int layerWidth_ = 0, layerHeight_ = 0;
    float scale_ = 1, offsetX_ = 0, offsetY_ = 0;
    float zoom_ = 1;
    Vec2 camera_{};       // the point of the table the zoomed view is centred on
    bool placed_ = false;  // whether the camera has been anywhere yet
    Uint64 followedAt_ = 0;
    SDL_Texture* lightMap_ = nullptr;
    int lightWidth_ = 0, lightHeight_ = 0;
    bool lighting_ = true;
    bool baked_ = false;  // the artwork is a pre-rendered picture of the whole table
};
