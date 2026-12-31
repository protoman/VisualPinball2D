// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
#include "moment.hpp"

void Moment::capture(Game& game, const Table& table) {
    const Physics& physics = game.physics();
    stage_.balls_ = physics.balls();
    stage_.flippers_ = physics.flippers();
    stage_.hasLane_ = physics.hasLane();
    stage_.lane_ = physics.lane();
    stage_.plungerVisible_ = physics.plungerVisible();
    stage_.pull_ = physics.plungerDrawnPull(0);
    stage_.travel_ = physics.plungerTravel();
    stage_.plungerWidth_ = physics.plungerWidth();
    const Vec2 rod = physics.plungerDrawn(0);
    stage_.rest_ = {rod.x, rod.y - stage_.pull_ * stage_.travel_};

    const size_t count = table.items.size();
    parts_.resize(count);
    stage_.dropped_.resize(count);
    for (size_t n = 0; n < count; ++n) {
        const int i = int(n);
        const ItemType type = table.items[n].type;
        Part& p = parts_[n];
        stage_.dropped_[n] = physics.dropped(i);
        p.visible = game.visible(i);
        p.changed = game.changed(i);
        p.look = game.look(i);
        if (p.changed) p.image = game.image(i);
        if (type == ItemType::Light) {
            p.lit = game.lit(i);
            p.brightness = game.brightness(i);
            p.shift = game.shift(i);
            p.color[0] = game.lampColor(i, false);
            p.color[1] = game.lampColor(i, true);
        }
        if (type == ItemType::Gate || type == ItemType::Spinner) p.swing = game.swing(i);
        if (type == ItemType::Bumper) p.struck = game.struck(i);
        if (type == ItemType::Flasher || type == ItemType::Light || type == ItemType::Primitive) p.flash = game.flash(i);
        const unsigned moves = game.moves(i);
        if (type == ItemType::Primitive && moves != p.moves) {
            Item posed = table.items[n];
            game.pose(posed, i);
            posed_.insert_or_assign(i, std::move(posed));
        }
        p.moves = moves;
    }

    backglass_ = game.backglass();
    romRunning_ = game.romRunning();
    launchPull_ = game.launchPull();
    display_ = game.display();
    const FlexScreen* screen = game.screen();
    screen_ = screen != nullptr;
    if (!screen) return;
    shown_.show = screen->show;
    shown_.run = screen->run;
    shown_.width = screen->width;
    shown_.height = screen->height;
    shown_.color = screen->color;
    shown_.segments = screen->segments;
    shown_.folder = screen->folder;
    copy(screen->stage, shown_.stage);
}

void Moment::copy(const FlexActor& from, FlexActor& to) {
    // What drawing found out about the pictures goes back to the script's actor.
    if (to.file == from.file && to.naturalWidth > 0) {
        from.naturalWidth = to.naturalWidth;
        from.naturalHeight = to.naturalHeight;
        from.length = to.length;
    }
    std::vector<const FlexActor*> children = std::move(to.children);
    to = from;
    children.clear();
    for (const FlexActor* child : from.children) {
        std::unique_ptr<FlexActor>& mine = actors_[child];
        if (!mine) mine = std::make_unique<FlexActor>();
        copy(*child, *mine);
        children.push_back(mine.get());
    }
    to.children = std::move(children);
}

void Moment::pose(Item& item, int index) const {
    const auto found = posed_.find(index);
    if (found != posed_.end()) item = found->second;
}
