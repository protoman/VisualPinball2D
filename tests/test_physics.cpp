// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
#include <tuple>
#include <cmath>
#include <cstdio>
#include "physics.hpp"
#include "rom.hpp"

static int failures = 0;
#define CHECK(x) \
    do { if (!(x)) { std::printf("%s:%d failed: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

static void run(Physics& p, float seconds) {
    for (int i = 0; i < int(seconds / Physics::kStep); ++i) p.step();
}

static Table emptyTable() {
    Table t;
    t.right = 1000;
    t.bottom = 2000;
    return t;
}

static Item flipper() {
    Item f;
    f.type = ItemType::Flipper;
    f.center = {300, 1800};
    f.length = 130;
    f.baseRadius = 22;
    f.endRadius = 13;
    f.startAngle = 120;
    f.endAngle = 70;
    return f;
}

int main() {
    {  // a ball wedged in a notch is searched for and knocked loose
        Table t = emptyTable();
        Item notch;
        notch.type = ItemType::Wall;
        notch.heightTop = 50;
        for (const Vec2 at : {Vec2{400, 900}, Vec2{500, 1000}, Vec2{600, 900}, Vec2{600, 1040}, Vec2{400, 1040}}) {
            ControlPoint point;
            point.pos = at;
            notch.points.push_back(point);
        }
        t.items.push_back(notch);
        Physics p(t);
        Ball ball = p.ball();
        ball.pos = {500, 900};
        ball.vel = {};
        p.setBall(ball);
        run(p, 2);
        CHECK(std::fabs(p.ball().pos.x - 500) < 5);  // caught
        run(p, 5);
        CHECK(std::fabs(p.ball().pos.x - 500) > 50 || p.drains() > 0);
    }
    {  // back in the same trap, it is taken out and put at the start
        Table t = emptyTable();
        Item cup;  // too deep for any knock to clear
        cup.type = ItemType::Wall;
        cup.heightTop = 50;
        for (const Vec2 at : {Vec2{400, 300}, Vec2{430, 300}, Vec2{430, 1000}, Vec2{570, 1000},
                              Vec2{570, 300}, Vec2{600, 300}, Vec2{600, 1040}, Vec2{400, 1040}}) {
            ControlPoint point;
            point.pos = at;
            cup.points.push_back(point);
        }
        Item plunger;
        plunger.type = ItemType::Plunger;
        plunger.center = {900, 1900};
        t.items = {cup, plunger};
        Physics p(t);
        Ball ball = p.ball();
        ball.pos = {500, 900};
        ball.vel = {};
        p.setBall(ball);
        run(p, 5);
        CHECK(p.ball().pos.x < 600 && p.ball().searches == 1);  // knocked, still there
        run(p, 8);
        CHECK(std::fabs(p.ball().pos.x - 900) < 5);
    }
    {  // a ball falling square onto a bumper does not bounce on it for ever
        Table t = emptyTable();
        Item bumper;
        bumper.type = ItemType::Bumper;
        bumper.center = {500, 1000};
        bumper.radius = 45;
        t.items = {bumper};
        Physics p(t);
        Ball ball = p.ball();
        ball.pos = {500, 800};
        ball.vel = {};
        p.setBall(ball);
        run(p, 8);
        CHECK(p.drains() > 0 || std::fabs(p.ball().pos.x - 500) > 60);
    }
    {  // a spinner hit by the ball turns, slows and comes to rest hanging
        Table t = emptyTable();
        Item spinner;
        spinner.type = ItemType::Spinner;
        spinner.center = {500, 1000};
        spinner.length = 100;
        spinner.rotation = 0;
        t.items = {spinner};
        Physics p(t, true);  // no new ball when this one drains
        Ball ball;
        ball.pos = {500, 940};
        ball.vel = {0, 800};
        p.setBall(ball);
        run(p, 0.2);
        CHECK(p.swingAngle(0) != 0);
        run(p, 8);
        CHECK(p.swingAngle(0) == 0);
    }
    for (const bool scripted : {false, true}) {  // only a script drops walls
        Table t = emptyTable();
        Item wall;
        wall.type = ItemType::Wall;
        wall.heightTop = 50;
        wall.droppable = true;
        wall.hasHitEvent = true;
        for (const Vec2 p : {Vec2{300, 1000}, Vec2{700, 1000}, Vec2{700, 1100}, Vec2{300, 1100}}) {
            ControlPoint point;
            point.pos = p;
            wall.points.push_back(point);
        }
        t.items = {wall};
        Physics p(t, scripted);
        Ball ball;
        ball.pos = {500, 900};
        ball.vel = {0, 1500};
        p.setBall(ball);
        run(p, 0.2);
        CHECK(!p.dropped(0));
    }
    {  // a moulded ramp is climbed from its mouth, and is solid where it runs low
        Table t = emptyTable();
        Item model;
        model.type = ItemType::Primitive;
        model.size[0] = model.size[1] = model.size[2] = 1;
        // A floor 100 wide, rising from the playfield at y = 1000 to 100 at y = 600.
        for (const auto& [x, y, z] : {std::tuple{450.f, 1000.f, 0.f}, {550.f, 1000.f, 0.f},
                                      {450.f, 600.f, 100.f}, {550.f, 600.f, 100.f}})
            model.mesh.vertices.push_back({x, y, z, 0, 0, 1, 0, 0});
        model.mesh.indices = {0, 1, 2, 1, 3, 2};
        t.items = {model};
        Physics p(t, true);
        Ball ball;
        ball.pos = {500, 1040};
        ball.vel = {0, -1600};
        p.setBall(ball);
        float top = 0;
        for (int i = 0; i < 1000; ++i) p.step(), top = std::max(top, p.ball().z);
        CHECK(top > 30);
        CHECK(p.ball().pos.y > 1000 && p.ball().z == 0);  // and rolls back out
        // From the side, where the floor is 40 up, there is no way in.
        ball.pos = {380, 840};
        ball.vel = {1500, 0};
        p.setBall(ball);
        float furthest = 0;
        for (int i = 0; i < 100; ++i) p.step(), furthest = std::max(furthest, p.ball().pos.x);
        CHECK(furthest < 450);
    }
    {  // a ball coming down on a wall lands on its top
        Table t = emptyTable();
        Item block;
        block.type = ItemType::Wall;
        block.heightTop = 60;
        for (const Vec2 at : {Vec2{400, 400}, Vec2{600, 400}, Vec2{600, 600}, Vec2{400, 600}}) {
            ControlPoint point;
            point.pos = at;
            block.points.push_back(point);
        }
        t.items = {block};
        Physics p(t, true);
        Ball ball;
        ball.pos = {500, 500};
        ball.z = 120;
        p.setBall(ball);
        run(p, 0.2);
        CHECK(p.ball().z == 60);
    }
    {  // a glancing blow sets the ball spinning, and it is seen to turn
        Physics p(emptyTable(), true);
        Ball ball;
        ball.pos = {60, 1000};
        ball.vel = {-1500, 800};
        p.setBall(ball);
        run(p, 0.2);
        CHECK(p.ball().spin != 0);
        CHECK(p.ball().turned[2][2] < 0.99f);
    }
    {  // a hole lets the ball fall to the run below, which leads to a kicker
        Table t = emptyTable();
        Item hole;
        hole.type = ItemType::Kicker;
        hole.center = {500, 400};
        hole.radius = 30;
        hole.fallThrough = true;
        Item run_;
        run_.type = ItemType::Ramp;
        run_.heightBottom = run_.heightTop = -80;
        run_.width = run_.widthEnd = 65;
        for (const Vec2 at : {Vec2{500, 380}, Vec2{500, 1200}}) {
            ControlPoint point;
            point.pos = at;
            run_.points.push_back(point);
        }
        Item catcher = hole;
        catcher.fallThrough = false;
        catcher.center = {500, 1190};
        t.items = {hole, run_, catcher};
        Physics p(t, true);
        Ball ball;
        ball.pos = {500, 385};
        ball.vel = {0, 100};
        p.setBall(ball);
        run(p, 0.1);
        CHECK(p.ball().under);
        run(p, 5);
        CHECK(p.ball().heldBy == 2);
        p.kick(2, 0, 10);
        CHECK(!p.ball().under && p.ball().z == 0);
    }
    {  // a steeper table pulls the ball down harder
        const auto speed = [](float slope) {
            Table t = emptyTable();
            t.slope = slope;
            Physics p(t);
            Ball ball = p.ball();
            ball.pos = {500, 300};
            ball.vel = {};
            p.setBall(ball);
            run(p, 0.5f);
            return p.ball().vel.y;
        };
        CHECK(speed(6.5f) > 1.2f * speed(5.f));
    }
    {  // an open table drains, and the ball comes back
        Table t = emptyTable();
        Physics p(t);
        run(p, 3);
        CHECK(p.drains() > 0);
    }
    {  // the ball rests on the plunger and a full pull sends it up the table
        Table t = emptyTable();
        Item plunger;
        plunger.type = ItemType::Plunger;
        plunger.center = {950, 1900};
        plunger.width = 45;
        plunger.stroke = 120;
        plunger.parkPosition = 0.25f;
        t.items.push_back(plunger);
        Physics p(t);
        run(p, 2);
        CHECK(std::fabs(p.ball().pos.y - (1810 - Physics::kBallRadius)) < 2);
        p.setPlunger(true);
        run(p, 1);
        p.setPlunger(false);
        float highest = p.ball().pos.y;
        for (int i = 0; i < 1500; ++i) {
            p.step();
            highest = std::min(highest, p.ball().pos.y);
        }
        CHECK(highest < 200);
    }
    {  // a flipper holds a slow ball and throws it when raised
        Table t = emptyTable();
        t.items.push_back(flipper());
        Physics p(t);
        p.setBall({{360, 1790}, {0, 0}});
        p.step();
        CHECK(p.flippers()[0].left);
        p.setFlippers(true, false);
        float fastestUp = 0;
        for (int i = 0; i < 100; ++i) {
            p.step();
            fastestUp = std::min(fastestUp, p.ball().vel.y);
        }
        CHECK(fastestUp < -1000);
        CHECK(std::fabs(p.flippers()[0].angle - 70) < 0.01f);
    }
    {  // a bumper pushes the ball away faster than it arrived
        Table t = emptyTable();
        Item bumper;
        bumper.type = ItemType::Bumper;
        bumper.center = {500, 1000};
        bumper.radius = 45;
        t.items.push_back(bumper);
        Physics p(t);
        p.setBall({{500, 900}, {0, 200}});
        float fastestUp = 0;
        for (int i = 0; i < 300; ++i) {
            p.step();
            fastestUp = std::min(fastestUp, p.ball().vel.y);
        }
        CHECK(fastestUp < -1000);
    }
    {  // a drop target gets out of the way when hit; a fixed one does not
        for (bool droppable : {true, false}) {
            Table t = emptyTable();
            Item target;
            target.type = ItemType::HitTarget;
            target.center = {500, 1000};
            target.width = 60;
            target.droppable = droppable;
            t.items.push_back(target);
            Physics p(t);
            p.setBall({{500, 900}, {0, 900}});
            run(p, 0.2f);
            CHECK(p.dropped(0) == droppable);
        }
    }
    {  // a ramp: a fast ball climbs it and leaves the top, a slow one rolls back
        Item ramp;
        ramp.type = ItemType::Ramp;
        ramp.points = {{{500, 1500}, false, false}, {{500, 700}, false, false}};
        ramp.width = ramp.widthEnd = 80;
        ramp.heightTop = 100;
        ramp.wallLeft = ramp.wallRight = 60;
        for (bool fast : {true, false}) {
            Table t = emptyTable();
            t.items.push_back(ramp);
            Physics p(t, true);  // no automatic new ball after a drain
            p.setBall({{500, 1540}, {0, fast ? -3000.f : -900.f}});
            float highest = 0, furthest = 1540;
            for (int i = 0; i < 1200; ++i) {
                p.step();
                highest = std::max(highest, p.ball().z);
                furthest = std::min(furthest, p.ball().pos.y);
            }
            CHECK(fast ? highest > 99 && furthest < 650 : highest > 1 && highest < 60 && furthest > 1000);
        }
    }
    {  // the ball passes under things that are higher than it is, and hits them otherwise
        for (float bottom : {60.f, 0.f}) {
            Table t = emptyTable();
            Item wall;
            wall.type = ItemType::Wall;
            wall.heightBottom = bottom;
            wall.heightTop = bottom + 30;
            wall.points = {{{300, 1000}, false, false}, {{700, 1000}, false, false},
                           {{700, 1020}, false, false}, {{300, 1020}, false, false}};
            t.items.push_back(wall);
            Physics p(t);
            p.setBall({{500, 900}, {0, 900}});
            run(p, 0.25f);
            CHECK((p.ball().pos.y > 1050) == (bottom > 0));
        }
    }
    if (!failures) std::printf("physics: all checks passed\n");
    // A ball dropped dead straight on a level ledge does not balance there.
    {
        Table c;
        c.right = 1000;
        c.bottom = 2000;
        Item ledge;
        ledge.type = ItemType::Wall;
        ledge.name = "Ledge";
        ledge.points = {{{480, 530}}, {{520, 530}}, {{520, 560}}, {{480, 560}}};
        c.items = {ledge};
        Physics p(c);
        p.setBall({{500, 480}, {0, 0}});
        for (int ms = 0; ms < 2500; ++ms) p.step();
        CHECK(!p.balls().empty() && p.ball().pos.y > 600);
        CHECK(p.ball().searches == 0);
    }
    // A ball set down with a kick of no strength is a captive: it stays put.
    {
        Table c;
        c.right = 1000;
        c.bottom = 2000;
        Item kicker;
        kicker.type = ItemType::Kicker;
        kicker.name = "Cap";
        kicker.center = {500, 500};
        kicker.radius = 25;
        Item ledge;
        ledge.type = ItemType::Wall;
        ledge.name = "Ledge";
        ledge.points = {{{400, 530}}, {{600, 530}}, {{600, 560}}, {{400, 560}}};
        c.items = {kicker, ledge};
        Physics p(c, true);
        p.createBall(0);
        p.kick(0, 0, 0);
        for (int ms = 0; ms < 30000; ++ms) p.step();
        CHECK(p.balls().size() == 1 && std::fabs(p.ball().pos.x - 500) < 40 && std::fabs(p.ball().pos.y - 505) < 40);
        CHECK(p.ball().searches == 0);
    }

    {  // elasticity falloff: a harder hit keeps less of its speed
        const auto rebound = [](float falloff, float speed) {
            Table t = emptyTable();
            t.slope = 0;
            Item band;
            band.type = ItemType::Rubber;
            band.heightTop = 30, band.widthEnd = 10;
            band.elasticity = 0.85f, band.falloff = falloff, band.ownPhysics = true;
            for (const Vec2 at : {Vec2{100, 1000}, Vec2{900, 1000}, Vec2{900, 1040}, Vec2{100, 1040}}) {
                ControlPoint point;
                point.pos = at;
                band.points.push_back(point);
            }
            t.items = {band};
            Physics p(t);
            Ball ball = p.ball();
            ball.pos = {500, 960};
            ball.vel = {0, speed};
            p.setBall(ball);
            for (int i = 0; i < 100 && p.ball().vel.y > 0; ++i) p.step();
            return -p.ball().vel.y / speed;
        };
        CHECK(rebound(0.4f, 3000) < rebound(0.4f, 500) - 0.1f);
        CHECK(std::fabs(rebound(0, 3000) - rebound(0, 500)) < 0.05f);
    }
    {  // a physics material takes the place of an item's own surface
        Table t = emptyTable();
        t.surfaces["soft"] = {0.05f, 0, 0};
        Item wall;
        wall.type = ItemType::Wall;
        wall.heightTop = 50;
        wall.elasticity = 0.3f, wall.physicsMaterial = "soft";
        for (const Vec2 at : {Vec2{100, 1000}, Vec2{900, 1000}, Vec2{900, 1040}, Vec2{100, 1040}}) {
            ControlPoint point;
            point.pos = at;
            wall.points.push_back(point);
        }
        t.items = {wall};
        Physics p(t);
        Ball ball = p.ball();
        ball.pos = {500, 960};
        ball.vel = {0, 1000};
        p.setBall(ball);
        float up = 0;
        for (int i = 0; i < 60; ++i) p.step(), up = std::min(up, p.ball().vel.y);
        CHECK(up > -100);
    }
    {  // rolling friction slows a ball on a level table
        Table t = emptyTable();
        t.slope = 0;
        Physics p(t);
        Ball ball = p.ball();
        ball.pos = {200, 500};
        ball.vel = {400, 0};
        p.setBall(ball);
        run(p, 1);
        CHECK(p.ball().vel.x < 400 * std::exp(-0.15f) - 60);
    }
    {  // a coil that ramps up moves the flipper later, and scripts can tune it
        Table t = emptyTable();
        t.items = {flipper()};
        Physics sharp(t), gradual(t);
        gradual.tuneFlipper(0, "rampup", 4);
        sharp.setFlippers(true, true);
        gradual.setFlippers(true, true);
        run(sharp, 0.012f);
        run(gradual, 0.012f);
        CHECK(std::fabs(gradual.flippers()[0].angle - 120) < std::fabs(sharp.flippers()[0].angle - 120) - 3);
        run(gradual, 0.2f);
        CHECK(std::fabs(gradual.flippers()[0].angle - 70) < 0.5f);
    }

    {  // a script may move the end of a flipper's stroke as it plays
        Table t = emptyTable();
        t.items = {flipper()};
        Physics p(t);
        p.tuneFlipper(0, "endangle", 85);
        p.setFlippers(true, true);
        run(p, 0.2f);
        CHECK(std::fabs(p.flippers()[0].angle - 85) < 0.5f);
        p.tuneFlipper(0, "endangle", 70);  // and while it is held up
        run(p, 0.2f);
        CHECK(std::fabs(p.flippers()[0].angle - 70) < 0.5f);
    }

    {  // a pulsed coil of a machine's own board stays on between the pulses
        rom::Steadier s;
        CHECK((s.filter({{51, 1}}, 0) == rom::Changes{{51, 1}}));
        CHECK(s.filter({{51, 0}}, 16).empty());
        CHECK(s.filter({{51, 1}}, 200).empty());
        CHECK(s.filter({{51, 0}}, 216).empty());
        CHECK(s.filter({}, 400).empty());
        CHECK((s.filter({}, 470) == rom::Changes{{51, 0}}));
        CHECK((s.filter({{46, 1}, {46, 0}}, 500) == rom::Changes{{46, 1}, {46, 0}}));  // flippers as they come
    }

    return failures ? 1 : 0;
}
