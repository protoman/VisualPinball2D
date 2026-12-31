// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// 2D ball physics on the playfield plane. Lengths in VP units, time in seconds.
#pragma once
#include <map>
#include <string>
#include <utility>
#include <vector>
#include "table.hpp"

struct Ball {
    Vec2 pos, vel;
    int id = 0;
    float z = 0, vz = 0;   // height of the underside above the playfield
    int ramp = -1;         // ramp it is rolling on
    bool under = false;    // below the playfield, having dropped through a hole
    bool thrown = false;   // tossed into the air, and not yet down
    int passing = -1;      // wall item raised around it there, which lets it by
    int heldBy = -1;       // kicker item holding it
    int leaving = -1;      // kicker item it was just shot out of
    Vec2 restingAt;        // ball search: where it has been lingering,
    int still = 0;         // for how many steps,
    int searches = 0;      // how often it has been knocked loose
    long searchedAt = 0;   // step of the latest one
    Vec2 searchedFrom;     // and where it was lying then
    bool captive = false;  // set down in its place to stay there,
    Vec2 home;             // which is here
    float spin = 0;        // about the upright axis, as a speed at its surface
    // How it is turned, for drawing: where its own x, y and z axes point, with
    // z towards the glass.
    float turned[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
};

struct Flipper {
    Vec2 center;
    float baseRadius = 0, endRadius = 0, length = 0;
    float rest = 0, up = 0;  // degrees, 0 = up, clockwise
    float angle = 0;
    float speed = 0;         // degrees per second during the last step
    float upSpeed = 0;       // degrees per second it can flip up at
    bool left = false;
    bool engaged = false;
    int item = -1;
    float z = 0;             // height of the surface it is mounted on
    float downSpeed = 0;     // degrees per second it drops at
    float rate = 0;          // how fast it is turning now, building up to those
    // The table's settings, which its script may change as it plays.
    float returnStrength = 0.058f, rampUp = 0, mass = 1, strength = 2500;
    float elasticity = 0.8f, falloff = 0.4f, friction = 0.6f;
    float scatter = 0;  // radians
    float torqueDamping = 0.75f, dampingAngle = 6;
    Vec2 tip() const;
};

struct Event {
    enum Type { Hit, UnHit, Slingshot, Spin };
    Type type;
    int item;
    int ball;
};

class Physics {
public:
    static constexpr float kStep = 0.001f;
    static constexpr float kBallRadius = 25.f;

    // With scripted set, the table script creates balls and works the kickers.
    explicit Physics(const Table& table, bool scripted = false);
    void step();
    std::vector<Event> takeEvents() { return std::exchange(events_, {}); }

    void resetBall();  // unscripted play only
    void setFlippers(bool left, bool right);
    void setFlipper(int item, bool engaged);
    void setPlunger(bool held);  // releasing fires
    void firePlunger();          // at full strength if nobody pulled it, as coils do
    // The strengths a table sets, in its own units.
    void setFlipperStrength(int item, float strength);
    void setBumperForce(int item, float force);
    void setFireSpeed(float speed) { fireSpeed_ = speed; }
    // Where a gate or spinner has swung to, degrees.
    float swingAngle(int item) const;
    void setOpen(int item, bool open);  // gates: held up, out of the ball's way
    bool open(int item) const { return open_[size_t(item)]; }
    void setKickOff(int item, bool off) { kickOff_[size_t(item)] = off; }  // slingshots
    bool kickOff(int item) const { return kickOff_[size_t(item)]; }
    void setThreshold(int item, float threshold);  // of a slingshot or bumper, in VP speed

    int createBall(int item);    // held if item is a kicker; returns the ball id
    void destroyBall(int item);  // the ball held by this kicker
    // Speed in VP units per 10 ms; incline, in radians, throws it upwards.
    void kick(int item, float degrees, float speed, float incline = 0);
    int ballCount(int item) const;
    void moveFlipper(int item, Vec2 center);
    void nudge(float degrees, float force);
    void setDropped(int item, bool dropped);
    void setEnabled(int item, bool enabled) { disabled_[size_t(item)] = !enabled; }  // kickers
    bool enabled(int item) const { return !disabled_[size_t(item)]; }
    void setCollidable(int item, bool on) { off_[size_t(item)] = !on; }
    bool collidable(int item) const { return !off_[size_t(item)]; }
    bool dropped(int item) const { return dropped_[size_t(item)]; }

    const std::vector<Ball>& balls() const { return balls_; }
    Ball* findBall(int id);
    const Ball& ball() const { return balls_.front(); }
    void setBall(const Ball& b) { balls_.assign(1, b); }
    const std::vector<Flipper>& flippers() const { return flippers_; }
    bool hasPlunger() const { return hasPlunger_; }
    // Some tables hide theirs: a coil kickback, or a launcher they model themselves.
    // Whether a ramp passes over the ball, so that it is seen through one.
    bool underRamp(const Ball& ball) const;
    // Changes one of a flipper's settings, by the name scripts give it.
    void tuneFlipper(int item, const std::string& name, float value);
    bool plungerVisible() const { return hasPlunger_ && plungerVisible_; }
    // Where a ball waits to be launched, if the table has such a place.
    bool hasLane() const { return hasLane_; }
    Vec2 lane() const { return lane_; }
    // Where the tip is now: it rests at plunger_ and is pulled down from there.
    Vec2 plungerPosition() const { return {plunger_.x, plunger_.y + pull_ * travel_}; }
    // As drawn for a player holding the key on a table that does not pull it.
    float plungerDrawnPull(float held) const { return std::max(pull_, held); }
    Vec2 plungerDrawn(float held) const { return {plunger_.x, plunger_.y + std::max(pull_, held) * travel_}; }
    float plungerWidth() const { return plungerWidth_; }
    float plungerTravel() const { return travel_; }  // of the tip, when pulled all the way
    float momentum() const { return momentum_; }
    void setMomentum(float value) { momentum_ = value; }
    float pullSpeed() const { return pullSpeed_; }
    void setPullSpeed(float value) { pullSpeed_ = value; }
    int drains() const { return drains_; }
    int created() const { return nextId_ - 1; }  // balls ever put into play
    void clearBalls() { balls_.clear(); }

private:
    // A thick line (a circle when a == b) that the ball bounces off.
    struct Collider {
        Vec2 a, b;
        float radius = 0;
        float restitution = 0.5f;
        float kick = 0;       // speed given by slingshots and bumpers
        float threshold = 0;  // impact speed needed to trigger the kick
        int item = -1;
        float zLow = 0, zHigh = 50;  // heights it occupies
        Vec2 face{};                 // if set, only solid from the side it points to
        float falloff = 0, friction = 0.3f;  // see Surface
        float scatter = 0;                   // radians, the most a knock strays
    };
    // A place or line that reports the ball without deflecting it.
    struct Zone {
        ItemType type;
        Vec2 a, b;
        float radius;
        int item;
        float z;
        float depth = 0;     // of a hole: how far down it drops the ball
        bool catches = false;  // a kicker at the end of a run below the playfield
    };
    struct Ramp {
        std::vector<Vec2> path;
        std::vector<float> along;  // distance to each point of the path
        std::vector<float> heights;  // at each point of the path
        float lowest = 0;
        float startWidth, endWidth;
        int item;
        // Boxes round the whole path and round every few segments of it, so that
        // those far from a ball need not be measured.
        struct Box { Vec2 lo, hi; };
        static constexpr size_t kRun = 8;
        Box box;
        std::vector<Box> runs;
    };
    // Where a point is relative to a ramp.
    struct OnRamp {
        float distance, height, half;
        Vec2 tangent;
        float slope;
        bool beyond;  // past one of the open ends
        Vec2 centre;  // the nearest point of its middle
    };
    // The top of a raised wall, such as an upper playfield, carries the ball.
    struct Platform {
        std::vector<Vec2> outline;
        float height;
        int item;
    };
    float floorAt(Vec2 p, float below) const;
    // The floors of 3D models, such as moulded ramps, as triangles.
    struct Floor {
        Vec2 p[3];
        float z[3];
        int item;
    };
    // The highest of them under p that is no higher than below, and which way it rises.
    bool meshFloor(Vec2 p, float below, float& height, Vec2& rise) const;
    std::vector<Floor> floors_;
    std::vector<std::vector<int>> floorGrid_;  // floors over each cell
    std::vector<Platform> platforms_;
    void add(Collider c) { colliders_.push_back(c); }
    Surface surfaceOf(const Item& it) const;
    void applySurfaces();
    // Sloping rims in the playfield's own model, around holes and inserts.
    std::vector<Floor> dips_;
    std::vector<std::vector<int>> dipGrid_;
    void rollOverDips(Ball& ball);
    void buildRamp(const Item& it, int index);
    void buildMesh(const Item& it, int index);
    void addCeiling(Vec2 a, Vec2 b, float height, int item);
    void buildGrid();
    void linkSubways();
    bool overlaps(const Ball& ball, int item) const;
    float surfaceHeight(const std::string& surface, Vec2 at) const;
    static OnRamp locate(const Ramp& ramp, Vec2 p);
    void followRamps(Ball& ball);
    void searchFor(Ball& ball);  // knocks loose a ball that got stuck
    void stepBall(Ball& ball);
    void roll(Ball& ball, Vec2 moved);
    void collide(Ball& ball, const Collider& c);
    void collide(Ball& ball, const Flipper& f);
    // Returns the impact speed, and sets kicked if the collider fired.
    float bounce(Ball& ball, Vec2 normal, float depth, Vec2 surface, float restitution, float kick,
                 float threshold, bool* kicked = nullptr, float falloff = 0, float friction = 0.3f, float scatter = 0);
    void emit(Event::Type type, int item, int ball);

    const Table& table_;
    bool scripted_;
    float left_, top_, right_, bottom_;
    float gravity_ = 0;  // along the sloped playfield
    std::vector<Collider> colliders_;
    std::vector<std::vector<int>> grid_;  // colliders near each cell
    int columns_ = 1, rows_ = 1;
    std::vector<Ramp> ramps_;
    std::vector<Zone> zones_;
    struct Swing { bool spins = false; float angle = 0, speed = 0; };
    std::map<int, Swing> swings_;  // by item
    std::vector<float> mass_;      // flippers', by item
    float fireSpeed_ = 100, momentum_ = 100;
    float tablePull_ = 0.25f, pullSpeed_ = 0.25f;  // as the table has it, and as the script sets it
    float difficulty_ = 0.2f;
    std::vector<Flipper> flippers_;
    std::vector<Ball> balls_;
    std::vector<bool> dropped_, disabled_, off_;
    std::vector<bool> open_, kickOff_;
    std::vector<float> heights_;  // of kickers, per item
    std::vector<Event> events_;
    std::map<std::pair<int, int>, bool> inside_;  // (ball id, zone)
    std::map<std::pair<int, int>, long> quiet_;   // (item, ball id) -> step when it may report again
    long steps_ = 0;
    Vec2 plunger_, spawn_;
    Vec2 lane_;  // where a ball that cannot be freed is put back
    bool hasLane_ = false;
    float plungerWidth_ = 0, pull_ = 0, travel_ = 0;
    bool hasPlunger_ = false, plungerVisible_ = false, plungerHeld_ = false;
    int drains_ = 0, nextId_ = 1;
};
