// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// What one frame shows: a copy of everything drawing reads from a game, so that
// the game can go on in another thread while the frame is drawn.
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "game.hpp"
#include "physics.hpp"

class Moment {
public:
    // The balls and moving parts.
    class Stage {
    public:
        const std::vector<Ball>& balls() const { return balls_; }
        const std::vector<Flipper>& flippers() const { return flippers_; }
        bool dropped(int item) const { return dropped_[size_t(item)]; }
        bool hasLane() const { return hasLane_; }
        Vec2 lane() const { return lane_; }
        bool plungerVisible() const { return plungerVisible_; }
        Vec2 plungerDrawn(float held) const { return {rest_.x, rest_.y + std::max(pull_, held) * travel_}; }
        float plungerWidth() const { return plungerWidth_; }

    private:
        friend class Moment;
        std::vector<Ball> balls_;
        std::vector<Flipper> flippers_;
        std::vector<bool> dropped_;
        Vec2 lane_{}, rest_{};
        bool hasLane_ = false, plungerVisible_ = false;
        float pull_ = 0, travel_ = 0, plungerWidth_ = 0;
    };

    // Takes the copy. The game must not be running meanwhile.
    void capture(Game& game, const Table& table);

    const Stage& physics() const { return stage_; }
    bool lit(int item) const { return parts_[size_t(item)].lit; }
    float brightness(int item) const { return parts_[size_t(item)].brightness; }
    float swing(int item) const { return parts_[size_t(item)].swing; }
    float struck(int item) const { return parts_[size_t(item)].struck; }
    Look look(int item) const { return parts_[size_t(item)].look; }
    Flash flash(int item) const { return parts_[size_t(item)].flash; }
    Vec2 shift(int item) const { return parts_[size_t(item)].shift; }
    bool visible(int item) const { return parts_[size_t(item)].visible; }
    bool changed(int item) const { return parts_[size_t(item)].changed; }
    unsigned moves(int item) const { return parts_[size_t(item)].moves; }
    std::string image(int item) const { return parts_[size_t(item)].image; }
    uint32_t lampColor(int item, bool full) const { return parts_[size_t(item)].color[full]; }
    void pose(Item& item, int index) const;
    float launchPull() const { return launchPull_; }
    const BackglassState& backglass() const { return backglass_; }
    const FlexScreen* screen() const { return screen_ ? &shown_ : nullptr; }
    bool romRunning() const { return romRunning_; }
    const std::vector<std::string>& display() const { return display_; }

private:
    struct Part {
        bool lit = false, visible = true, changed = false;
        float brightness = 0, swing = 0, struck = 0;
        unsigned moves = 0;
        uint32_t color[2] = {0, 0};
        Look look;
        Flash flash;
        Vec2 shift{};
        std::string image;
    };
    void copy(const FlexActor& from, FlexActor& to);

    Stage stage_;
    std::vector<Part> parts_;
    std::map<int, Item> posed_;  // models the script has moved
    BackglassState backglass_;
    // The script's display, actor for actor. The copies stay where they are from
    // frame to frame, as whoever draws them remembers them by address.
    FlexScreen shown_;
    bool screen_ = false;
    std::map<const FlexActor*, std::unique_ptr<FlexActor>> actors_;
    std::vector<std::string> display_;
    float launchPull_ = 0;
    bool romRunning_ = false;
};
