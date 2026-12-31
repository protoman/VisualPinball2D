// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
#include "physics.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <map>
#include <set>
#include "shapes.hpp"

namespace {
constexpr float kDegrees = 3.14159265f / 180.f;
// One VP unit is about 0.54 mm. These are tuned by feel, not measured.
constexpr float kDamping = 0.15f;         // rolling loss, per second
constexpr float kMaxSpeed = 6000.f;       // 6 units per step, well under the ball radius
constexpr float kFlipperUp = 1500.f;      // degrees per second
constexpr float kFlipperDown = 700.f;
constexpr float kBumperKick = 1300.f;
constexpr float kSlingKick = 1200.f;
// A table's strengths are relative to these usual values. They were tuned for
// VPinball's physics, so only part of the difference is taken over.
constexpr float kUsualStrength = 2500.f, kUsualForce = 10.f;
float flipperFactor(float strength, float mass) {
    return std::clamp(std::sqrt(strength / std::max(mass, 0.1f) / kUsualStrength), 0.75f, 1.2f);
}
float bumperFactor(float force) { return std::clamp(std::sqrt(std::max(force, 0.f) / kUsualForce), 0.55f, 1.3f); }
constexpr float kKickScatter = 1.5f;      // degrees either way: no two kicks are alike
constexpr float kMinPlunge = 900.f, kMaxPlunge = 4200.f;
constexpr float kPullTime = 0.8f;         // seconds to pull the plunger fully
// Full gravity, for falling and climbing ramps. The playfield's tilt decides how
// much of it pulls the ball down the table: 1800 at 6.5 degrees.
constexpr float kRampGravity = 1800.f / 0.1132f;
constexpr float kGlass = 220.f;           // the underside of the cabinet's glass, for the ball's base
constexpr float kThrown = 1000.f;         // rising this fast, the ball has been thrown up
constexpr float kAirFall = 18000.f;       // gravity on a ball in free flight
constexpr float kFall = 8000.f;           // vertical, when dropping off something
constexpr float kLip = 5.f;          // edges this low are rolled over
constexpr float kHardLanding = 150.f;  // falling speed that counts as a drop
constexpr float kGuideWidth = 20.f;       // ramps thinner than this only steer the ball
constexpr int kStuckSteps = 3000;        // this long without moving means stuck
constexpr float kStuckRadius = 30.f;     // jitter in place counts too
constexpr float kTipSpeed = 30.f;        // as good as still
constexpr float kTipPull = 250.f;        // and what tips it off a level edge
constexpr float kCaptiveReach = 200.f;   // a captive ball does not get farther than this
constexpr float kSearchSpeed = 700.f;
constexpr long kForget = 30000;          // steps after which a search is history
constexpr int kSearches = 3;             // then the ball goes back to the plunger,
constexpr float kSameTrap = 60.f;         // at once if it came back to lie this close
constexpr float kGrip = 0.08f;           // friction between the ball and a surface of the usual 0.3
constexpr float kRolling = 100.f;        // speed rolling friction takes from a ball each second
constexpr float kFalloffSpeed = 1850.f;  // a metre a second, which elasticity falloff counts in
constexpr float kDipPull = 0.6f;         // of the slope's pull: a rim turns a ball but cannot hold it
constexpr float kUsualReturn = 0.058f;   // flipper return strength
constexpr float kCoilRamp = 0.003f;      // seconds for each unit of a flipper's ramp up
constexpr float kKnock = 200.f;           // a hit slower than this takes no spin
constexpr float kSpinFade = 0.6f;        // share of side spin the playfield takes each second
constexpr float kKerb = 10.f;            // edges of a model lower than this are rolled over
constexpr float kStepUp = 20.f;           // height the ball can roll onto
constexpr float kCell = 100.f;

Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
Vec2 operator*(Vec2 a, float k) { return {a.x * k, a.y * k}; }
float dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
float length(Vec2 a) { return std::hypot(a.x, a.y); }
Vec2 polar(Vec2 c, float degrees, float r) {
    return {c.x + std::sin(degrees * kDegrees) * r, c.y - std::cos(degrees * kDegrees) * r};
}
// Position of the closest point to p on a-b, as a fraction of the segment.
float project(Vec2 p, Vec2 a, Vec2 b) {
    const Vec2 ab = b - a;
    const float len2 = dot(ab, ab);
    return len2 > 0 ? std::clamp(dot(p - a, ab) / len2, 0.f, 1.f) : 0.f;
}
}  // namespace

Vec2 Flipper::tip() const { return polar(center, angle, length); }

Physics::Physics(const Table& t, bool scripted)
    : table_(t), scripted_(scripted), left_(t.left), top_(t.top), right_(t.right), bottom_(t.bottom),
      dropped_(t.items.size(), false), disabled_(t.items.size(), false), off_(t.items.size(), false),
      open_(t.items.size(), false), kickOff_(t.items.size(), false),
      heights_(t.items.size(), 0.f) {
    gravity_ = kRampGravity * std::sin(t.slope * kDegrees);
    difficulty_ = t.difficulty;
    for (size_t i = 0; i < t.items.size(); ++i) {
        dropped_[i] = t.items[i].startsDropped;
        if (t.items[i].type == ItemType::Kicker) disabled_[i] = !t.items[i].enabled;
        off_[i] = !t.items[i].collidable;
    }
    // Cabinet sides and back. The front is open: falling past it drains the ball.
    for (const auto& [a, b] : {std::pair<Vec2, Vec2>{{left_, top_}, {right_, top_}},
                               {{left_, top_}, {left_, bottom_}},
                               {{right_, top_}, {right_, bottom_}}}) {
        Collider side{a, b};
        side.zHigh = 1000;  // as high as the glass
        add(side);
    }

    for (int index = 0; index < int(t.items.size()); ++index) {
        const Item& it = t.items[size_t(index)];
        const float surface = surfaceHeight(it.surface, it.center);
        heights_[size_t(index)] = surface;
        const auto across = [&](float width) {
            return std::pair<Vec2, Vec2>{polar(it.center, it.rotation + 90, width / 2),
                                         polar(it.center, it.rotation - 90, width / 2)};
        };
        switch (it.type) {
            case ItemType::Wall:
            case ItemType::Rubber: {
                std::vector<int> source;
                const auto path = spline(it.points, true, 6, &source);
                // A wall's top carries a ball that comes down on it; a raised one is
                // a floor even when too thin to have sides.
                if (it.type == ItemType::Wall && (it.heightBottom >= kStepUp || it.heightTop > kStepUp) && it.collidable)
                    platforms_.push_back({path, it.heightTop, index});
                if (it.type == ItemType::Wall && it.heightTop <= it.heightBottom) break;
                for (size_t i = 0; i + 1 < path.size(); ++i) {
                    Collider c{path[i], path[i + 1]};
                    c.item = index;
                    c.zLow = it.heightBottom;
                    c.zHigh = it.heightTop;
                    if (it.type == ItemType::Rubber) {
                        // A rubber is a band at its height, not a wall up from
                        // the playfield: one on an upper level is overhead.
                        c.zLow = it.heightTop - it.widthEnd / 2;
                        c.zHigh = it.heightTop + it.widthEnd / 2;
                        c.radius = it.widthEnd / 2;
                        c.restitution = 0.7f;
                    } else {
                        // Tables deaden some walls, such as the cups that catch a ball
                        // coming off a wire ramp.
                        c.restitution = std::clamp(it.elasticity, 0.05f, 0.35f);
                        if (it.points[size_t(source[i])].slingshot) {
                            c.kick = kSlingKick * it.slingForce / 80;
                            c.threshold = std::max(150.f, it.slingThreshold * 100);
                        }
                    }
                    add(c);
                }
                break;
            }
            case ItemType::Bumper:
                add({it.center, it.center, it.radius, 0.5f, kBumperKick * bumperFactor(it.force > 0 ? it.force : kUsualForce),
                     100, index, surface, surface + 50});
                break;
            case ItemType::HitTarget: {
                const auto [a, b] = across(it.width);
                add({a, b, 4, 0.5f, 0, 0, index, it.z, it.z + 50});
                break;
            }
            case ItemType::Gate:
            case ItemType::Spinner: {
                const auto [a, b] = across(it.length);
                zones_.push_back({it.type, a, b, 0, index, surface});
                swings_[index].spins = it.type == ItemType::Spinner;
                if (it.type == ItemType::Gate && !it.twoWay) {
                    Collider c{a, b, 3, 0.3f};
                    c.item = index;
                    c.zLow = surface + std::max(it.heightTop - 25, 0.f);
                    c.zHigh = surface + it.heightTop + 50;
                    c.face = polar({0, 0}, it.rotation, 1);  // the way the ball may pass
                    add(c);
                }
                break;
            }
            case ItemType::Trigger:
                zones_.push_back({it.type, it.center, it.center, it.radius, index, surface});
                break;
            case ItemType::Flipper: {
                Flipper f;
                f.center = it.center;
                f.baseRadius = it.baseRadius;
                f.endRadius = it.endRadius;
                f.length = it.length;
                f.rest = f.angle = it.startAngle;
                f.up = it.endAngle;
                f.left = std::sin(it.startAngle * kDegrees) > 0;  // tip points right
                f.item = index;
                f.z = surface;
                const float mass = it.force > 0 ? it.force : 1;
                mass_.resize(t.items.size(), 1);
                mass_[size_t(index)] = mass;
                f.mass = mass;
                f.strength = it.strength;
                f.returnStrength = it.returnStrength;
                f.rampUp = it.rampUp;
                f.torqueDamping = it.torqueDamping;
                f.dampingAngle = it.dampingAngle;
                const Surface rubber = surfaceOf(it);
                f.elasticity = rubber.elasticity;
                f.falloff = rubber.falloff;
                f.friction = rubber.friction;
                f.scatter = it.scatter * t.difficulty * kDegrees;
                f.upSpeed = kFlipperUp * flipperFactor(it.strength, mass);
                f.downSpeed = kFlipperDown * std::clamp(std::sqrt(std::max(it.returnStrength, 0.f) / kUsualReturn), 0.7f, 1.3f);
                if (f.length > 0) flippers_.push_back(f);
                break;
            }
            case ItemType::Plunger:
                // The shooter lane is on the right; others are kickbacks.
                if (hasPlunger_ && it.center.x < plunger_.x) break;
                hasPlunger_ = true;
                plungerVisible_ = it.visible;
                // VCEN is the fully pulled position; the tip parks most of a stroke above it.
                travel_ = it.stroke * it.parkPosition;
                fireSpeed_ = it.fireSpeed;
                momentum_ = it.momentum;
                tablePull_ = pullSpeed_ = it.pullSpeed;
                plunger_ = {it.center.x, it.center.y - it.stroke + travel_};
                plungerWidth_ = it.width > 0 ? it.width : 25;
                break;
            case ItemType::Kicker: {
                std::string name = it.name;
                for (char& ch : name) ch = char(std::tolower(static_cast<unsigned char>(ch)));
                // Without a script nothing could kick a ball out again, so only drains count.
                if (scripted_ || name.find("drain") != std::string::npos)
                    zones_.push_back({it.type, it.center, it.center, it.radius, index, surface});
                break;
            }
            case ItemType::Ramp: buildRamp(it, index); break;
            case ItemType::Primitive: buildMesh(it, index); break;
            default: break;
        }
    }

    // Some machines launch with a coil and have no plunger but the left kickback.
    // Without a script, let the plunger key work their auto plunger instead.
    if (!scripted_ && hasPlunger_ && plunger_.x < (t.left + t.right) / 2) {
        for (const Item& it : t.items) {
            std::string name = it.name;
            for (char& ch : name) ch = char(std::tolower(static_cast<unsigned char>(ch)));
            if (it.type != ItemType::Kicker || name.find("autoplunger") == std::string::npos) continue;
            plunger_ = it.center;
            travel_ = 60;
            plungerWidth_ = 50;
        }
    }

    const float centre = (left_ + right_) / 2;
    if (hasPlunger_ && plunger_.x > centre) {
        lane_ = {plunger_.x, plunger_.y - kBallRadius - 1};
        hasLane_ = true;
    } else {
        for (const Item& it : t.items) {
            std::string name = it.name;
            for (char& ch : name) ch = char(std::tolower(static_cast<unsigned char>(ch)));
            if (it.type != ItemType::Kicker || it.center.x <= centre || name.find("plunger") == std::string::npos) continue;
            lane_ = it.center;
            hasLane_ = true;
        }
    }

    if (hasPlunger_) {
        const float half = std::max(plungerWidth_ / 2, kBallRadius);
        add({{plunger_.x - half, plunger_.y}, {plunger_.x + half, plunger_.y}, 0, 0.2f});
        spawn_ = {plunger_.x, plunger_.y - kBallRadius - 1};
    } else {
        spawn_ = {(left_ + right_) / 2, top_ + 4 * kBallRadius};
    }
    applySurfaces();
    linkSubways();
    buildGrid();
    // A new ball must not be put into anything: a model of the plunger, say,
    // would shove it down past the tip. Set it just above instead.
    const auto blocked = [this](Vec2 at) {
        for (const Collider& c : colliders_) {
            if (c.zLow >= 2 * kBallRadius || c.zHigh - kLip <= 0) continue;
            const Vec2 d = at - (c.a + (c.b - c.a) * project(at, c.a, c.b));
            const float reach = kBallRadius + c.radius;
            if (reach > 0 && dot(d, d) < reach * reach) return true;
        }
        return false;
    };
    if (hasPlunger_) {
        float y = spawn_.y;
        while (y > spawn_.y - 4 * kBallRadius && blocked({spawn_.x, y})) --y;
        if (!blocked({spawn_.x, y})) spawn_.y = y;
    }
    if (!scripted_) resetBall();
}

// A real machine notices a ball that has gone missing and fires its coils to
// shake it free. A ball resting on a flipper or waiting at the plunger is fine.
void Physics::searchFor(Ball& ball) {
    if (ball.heldBy >= 0 || length(ball.pos - ball.restingAt) > kStuckRadius) {
        ball.restingAt = ball.pos;
        ball.still = 0;
        return;
    }
    if (++ball.still < kStuckSteps) return;
    ball.still = 0;
    // A captive ball rests where it belongs, and is no one's to move.
    if (ball.captive && length(ball.pos - ball.home) < kCaptiveReach) return;
    // Balls below the playfield may wait in a queue for the script.
    if (ball.under && std::any_of(balls_.begin(), balls_.end(), [&](const Ball& o) {
            return o.id != ball.id && o.under && length(o.pos - ball.pos) < 2 * kBallRadius + 10;
        }))
        return;
    if (hasLane_ && std::fabs(ball.pos.x - lane_.x) < 2 * kBallRadius && ball.pos.y > lane_.y - 200) return;
    for (const Flipper& f : flippers_) {  // cradled on a raised flipper
        if (!f.engaged) continue;
        const Vec2 tip = polar(f.center, f.angle, f.length);
        const Vec2 along = tip - f.center;
        const float t = std::clamp(dot(ball.pos - f.center, along) / std::max(dot(along, along), 1e-3f), 0.f, 1.f);
        if (length(ball.pos - (f.center + along * t)) < f.baseRadius + kBallRadius + 10) return;
    }
    // Shaken loose and back in the same trap: take it out, as an operator would.
    const bool again = ball.searchedAt > 0 && length(ball.pos - ball.searchedFrom) < kSameTrap;
    if (steps_ - ball.searchedAt > kForget) ball.searches = 0;
    ball.searchedAt = steps_;
    ball.searchedFrom = ball.pos;
    if (hasLane_ && (again || ball.searches >= kSearches)) {
        ball.pos = lane_;
        ball.vel = {};
        ball.z = ball.vz = 0;
        ball.under = false;
        ball.ramp = -1;
        ball.searches = 0;
        ball.searchedAt = 0;
        return;
    }
    // Up and to either side first, then harder and in other directions.
    constexpr float kDirections[] = {-40, 40, -100, 100, 0, 180};
    const float speed = kSearchSpeed * (1 + 0.4f * float(ball.searches));
    ball.vel = polar({0, 0}, kDirections[ball.searches++ % kSearches], speed);
}

bool Physics::underRamp(const Ball& ball) const {
    const float above = ball.z + 2 * kBallRadius - 10;  // clear of the ball
    for (const Ramp& r : ramps_) {
        if (off_[size_t(r.item)]) continue;
        const OnRamp o = locate(r, ball.pos);
        if (!o.beyond && o.distance <= o.half && o.height >= above) return true;
    }
    // A moulded ramp is a model whose floor slopes; flat ones are covers.
    if (floorGrid_.empty()) return false;
    const int column = std::clamp(int((ball.pos.x - left_) / kCell), 0, columns_ - 1);
    const int row = std::clamp(int((ball.pos.y - top_) / kCell), 0, rows_ - 1);
    for (int i : floorGrid_[size_t(row * columns_ + column)]) {
        const Floor& f = floors_[size_t(i)];
        const Vec2 u = f.p[1] - f.p[0], v = f.p[2] - f.p[0], d = ball.pos - f.p[0];
        const float det = u.x * v.y - u.y * v.x;
        const float a = (d.x * v.y - d.y * v.x) / det, b = (u.x * d.y - u.y * d.x) / det;
        if (a < 0 || b < 0 || a + b > 1 || off_[size_t(f.item)] || dropped_[size_t(f.item)]) continue;
        const float uz = f.z[1] - f.z[0], vz = f.z[2] - f.z[0];
        const Vec2 rise{(uz * v.y - vz * u.y) / det, (vz * u.x - uz * v.x) / det};
        if (f.z[0] + a * uz + b * vz >= above && length(rise) > 0.1f) return true;
    }
    return false;
}

// Holes that the ball falls through lead to ramps below the playfield, which
// carry it to a kicker at their end.
void Physics::linkSubways() {
    for (Zone& zone : zones_) {
        if (zone.type != ItemType::Kicker) continue;
        const bool hole = table_.items[size_t(zone.item)].fallThrough;
        for (const Ramp& r : ramps_) {
            if (r.lowest > -kBallRadius) continue;
            if (hole) {
                const OnRamp o = locate(r, zone.a);
                if (!o.beyond && o.distance <= o.half + zone.radius) zone.depth = std::min(zone.depth, o.height);
            } else if (length(zone.a - r.path.front()) < zone.radius + kBallRadius ||
                       length(zone.a - r.path.back()) < zone.radius + kBallRadius) {
                zone.catches = true;
            }
        }
    }
}

bool Physics::overlaps(const Ball& ball, int item) const {
    for (const Collider& c : colliders_) {
        if (c.item != item || ball.z >= c.zHigh - kLip || ball.z + 2 * kBallRadius <= c.zLow) continue;
        if (length(ball.pos - (c.a + (c.b - c.a) * project(ball.pos, c.a, c.b))) < kBallRadius + c.radius)
            return true;
    }
    return false;
}

// Below the playfield, scripts raise a wall behind a ball as it passes a switch,
// sometimes while it is still there: it stops the next one, not this one.
void Physics::setDropped(int item, bool dropped) {
    if (dropped_[size_t(item)] && !dropped)
        for (Ball& b : balls_)
            if (b.under && b.heldBy < 0 && overlaps(b, item)) b.passing = item;
    dropped_[size_t(item)] = dropped;
}

void Physics::buildRamp(const Item& it, int index) {
    Ramp r;
    std::vector<int> source;
    r.path = spline(it.points, false, 8, &source);
    if (r.path.size() < 2) return;
    r.along = {0};
    for (size_t i = 1; i < r.path.size(); ++i) r.along.push_back(r.along.back() + length(r.path[i] - r.path[i - 1]));
    if (r.along.back() <= 0) return;
    r.heights = rampHeights(it, r.path, source);
    r.lowest = *std::min_element(r.heights.begin(), r.heights.end());
    r.item = index;
    if (it.shape == 5) {  // a single wire is only a guide, not something to ride on
        for (size_t i = 0; i + 1 < r.path.size(); ++i) {
            const float a = r.heights[i];
            Collider c{r.path[i], r.path[i + 1], it.radius / 2, 0.3f};
            c.item = index;
            c.zLow = a;
            c.zHigh = a + std::max(it.wallLeft, 1.f);
            add(c);
        }
        return;
    }
    r.startWidth = it.shape ? it.wireSpan : it.width;
    r.endWidth = it.shape ? it.wireSpan : it.widthEnd;
    // A track is never narrower than the ball, or it would rattle between the
    // sides. A thin strip is a guide, and keeps its walls where they are.
    if (std::max(r.startWidth, r.endWidth) >= kGuideWidth) {
        r.startWidth = std::max(r.startWidth, 2 * kBallRadius + 4);
        r.endWidth = std::max(r.endWidth, 2 * kBallRadius + 4);
    }

    const auto edge = [&](size_t i, float side) {
        // The corner between the two segments that meet here, which may differ
        // much in length.
        const auto unit = [](Vec2 v) { return v * (1 / std::max(length(v), 1e-3f)); };
        const Vec2 in = unit(r.path[i] - r.path[i ? i - 1 : 0]);
        const Vec2 out = unit(r.path[std::min(i + 1, r.path.size() - 1)] - r.path[i]);
        const Vec2 d = in + out;
        const float len = std::max(length(d), 1e-3f);
        // Further out the sharper the bend, so that both sides keep their width.
        const float miter = i && i + 1 < r.path.size() ? 2 / std::max(len, 1.4f) : 1;
        const float t = r.along[i] / r.along.back();
        const float half = (r.startWidth + (r.endWidth - r.startWidth) * t) / 2;
        const Vec2 along = len > 1e-2f ? d * (1 / len) : out;
        return r.path[i] + Vec2{-along.y, along.x} * (side * half * miter);
    };
    for (size_t i = 0; i + 1 < r.path.size(); ++i) {
        const float a = r.heights[i];
        const float b = r.heights[i + 1];
        // Right of the direction of travel first: the y axis points down.
        for (const auto& [side, wall] : {std::pair<float, float>{1.f, it.wallRight}, {-1.f, it.wallLeft}}) {
            if (wall <= 0) {
                // An open side of a track still cannot be passed through from
                // beneath, where it is too low to go under.
                const float mid = (a + b) / 2;
                if (std::max(r.startWidth, r.endWidth) >= kGuideWidth && mid > kStepUp && mid < 2 * kBallRadius)
                    addCeiling(edge(i, side), edge(i + 1, side), mid, index);
                continue;
            }
            Collider c{edge(i, side), edge(i + 1, side), 0, 0.3f};
            c.item = index;
            c.zLow = std::min(a, b);
            c.zHigh = std::max(a, b) + wall;
            add(c);
        }
    }
    for (size_t i = 0; i + 1 < r.path.size(); ++i) {
        const Vec2 a = r.path[i], b = r.path[i + 1];
        const Vec2 lo{std::min(a.x, b.x), std::min(a.y, b.y)}, hi{std::max(a.x, b.x), std::max(a.y, b.y)};
        if (i % Ramp::kRun == 0) r.runs.push_back({lo, hi});
        Ramp::Box& run = r.runs.back();
        run.lo = {std::min(run.lo.x, lo.x), std::min(run.lo.y, lo.y)};
        run.hi = {std::max(run.hi.x, hi.x), std::max(run.hi.y, hi.y)};
    }
    r.box = r.runs.front();
    for (const Ramp::Box& run : r.runs) {
        r.box.lo = {std::min(r.box.lo.x, run.lo.x), std::min(r.box.lo.y, run.lo.y)};
        r.box.hi = {std::max(r.box.hi.x, run.hi.x), std::max(r.box.hi.y, run.hi.y)};
    }
    ramps_.push_back(std::move(r));
}

// A model blocks the ball where its surface is steep. It is cut at the height of
// the ball's centre, and at further levels for balls on ramps, so that openings
// in the model stay open.
// The edge of a floor overhead: it stops a ball too tall to pass under, and not
// one already high enough to roll onto it.
void Physics::addCeiling(Vec2 a, Vec2 b, float height, int item) {
    Collider c{a, b, 0, 0.35f};
    c.item = item;
    c.zLow = height;
    c.zHigh = height - kStepUp + kLip;
    add(c);
}

void Physics::buildMesh(const Item& it, int index) {
    std::string name = it.name;
    for (char& ch : name) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    // The playfield's own model only adds the walls of holes, which kickers handle.
    if (it.toy || it.mesh.vertices.empty()) return;
    struct Point { Vec2 p; float z; Vec2 out; };
    std::vector<Point> points;
    for (const MeshVertex& v : it.mesh.vertices) {
        float x = v.x * it.size[0] + it.rotTra[3], y = v.y * it.size[1] + it.rotTra[4],
              z = v.z * it.size[2] + it.rotTra[5];
        turnModel(it, x, y, z);
        float ax = v.nx, ay = v.ny, az = v.nz;
        turnModel(it, ax, ay, az);
        points.push_back({{it.center.x + x, it.center.y + y}, z + it.z, {ax, ay}});
    }
    // The playfield's own model: the walls of its holes are the kickers' work,
    // but the sloping rims round them turn a ball that rolls over.
    if (name == "playfield_mesh") {
        for (size_t i = 0; i + 2 < it.mesh.indices.size(); i += 3) {
            const uint32_t ia = it.mesh.indices[i], ib = it.mesh.indices[i + 1], ic = it.mesh.indices[i + 2];
            if (ia >= points.size() || ib >= points.size() || ic >= points.size()) continue;
            const Point t[3] = {points[ia], points[ib], points[ic]};
            const auto [low, high] = std::minmax({t[0].z, t[1].z, t[2].z});
            if (low > -0.3f || low < -30 || high > 1) continue;
            const Vec2 u = t[1].p - t[0].p, v = t[2].p - t[0].p;
            const float uz = t[1].z - t[0].z, vz = t[2].z - t[0].z, det = u.x * v.y - u.y * v.x;
            if (std::fabs(det) < 0.5f) continue;
            const float steep = std::hypot(uz * v.y - vz * u.y, vz * u.x - uz * v.x) / std::fabs(det);
            if (steep > 0.05f && steep < 1.7f)
                dips_.push_back({{t[0].p, t[1].p, t[2].p}, {t[0].z, t[1].z, t[2].z}, index});
        }
        return;
    }
    std::set<std::array<int, 5>> seen;
    // Edges of the floor: how many triangles share each, to find its rim.
    using Corner = std::array<int, 3>;
    std::map<std::pair<Corner, Corner>, std::pair<int, std::array<Point, 2>>> edges;
    for (size_t i = 0; i + 2 < it.mesh.indices.size(); i += 3) {
        const uint32_t ia = it.mesh.indices[i], ib = it.mesh.indices[i + 1], ic = it.mesh.indices[i + 2];
        if (ia >= points.size() || ib >= points.size() || ic >= points.size()) continue;
        const Point t[3] = {points[ia], points[ib], points[ic]};
        const Vec2 u = t[1].p - t[0].p, v = t[2].p - t[0].p;
        const float uz = t[1].z - t[0].z, vz = t[2].z - t[0].z;
        const float nx = u.y * vz - uz * v.y, ny = uz * v.x - u.x * vz, nz = u.x * v.y - u.y * v.x;
        const float n = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (n <= 0) continue;
        if (std::fabs(nz) / n > 0.5f) {
            const auto [low, high] = std::minmax({t[0].z, t[1].z, t[2].z});
            // Floors of runs below the playfield carry only a ball down there.
            if (high < -5 && low >= -200 && std::fabs(u.x * v.y - u.y * v.x) >= 0.5f)
                floors_.push_back({{t[0].p, t[1].p, t[2].p}, {t[0].z, t[1].z, t[2].z}, index});
            // Below the playfield or up by the glass is no place to roll.
            if (low < -5 || high > kGlass + 40 || std::fabs(u.x * v.y - u.y * v.x) < 0.5f) continue;
            floors_.push_back({{t[0].p, t[1].p, t[2].p}, {t[0].z, t[1].z, t[2].z}, index});
            // Where a floor comes down to less than a ball's height, nothing
            // gets further underneath.
            constexpr float kRoom = 2 * kBallRadius - 4;
            std::vector<Vec2> low_at;
            for (int k = 0; k < 3; ++k) {
                const Point &from = t[k], &to = t[(k + 1) % 3];
                if ((from.z < kRoom) != (to.z < kRoom))
                    low_at.push_back(from.p + (to.p - from.p) * ((kRoom - from.z) / (to.z - from.z)));
            }
            if (low_at.size() == 2) addCeiling(low_at[0], low_at[1], kRoom, index);
            for (int k = 0; k < 3; ++k) {
                const Point &from = t[k], &to = t[(k + 1) % 3];
                Corner a{int(std::lround(from.p.x)), int(std::lround(from.p.y)), int(std::lround(from.z))};
                Corner b{int(std::lround(to.p.x)), int(std::lround(to.p.y)), int(std::lround(to.z))};
                if (b < a) std::swap(a, b);
                auto& edge = edges[{a, b}];
                ++edge.first;
                edge.second = {from, to};
            }
            continue;
        }
        // One cut low down for kerbs and lips, then one every 40 up to the glass.
        for (int level = -1; level < 6; ++level) {
            const float height = level < 0 ? kKerb : kBallRadius + float(level) * 40;
            std::vector<Vec2> cut;
            for (int k = 0; k < 3; ++k) {
                const Point &p = t[k], &q = t[(k + 1) % 3];
                if ((p.z < height) != (q.z < height))
                    cut.push_back(p.p + (q.p - p.p) * ((height - p.z) / (q.z - p.z)));
            }
            if (cut.size() != 2) continue;
            Vec2 a = cut[0], b = cut[1];
            if (b.x < a.x || (b.x == a.x && b.y < a.y)) std::swap(a, b);
            if (!seen.insert({int(a.x / 3), int(a.y / 3), int(b.x / 3), int(b.y / 3), level}).second) continue;
            // A ball is round: an edge this low meets it nearer its middle.
            const float inset = level < 0 ? std::sqrt(height * (2 * kBallRadius - height)) - kBallRadius : 0.f;
            Collider c{a, b, inset, 0.35f};
            c.item = index;
            c.face = t[0].out + t[1].out + t[2].out;
            // These bounds make each level apply over its own 40 units of ball
            // height, with no gap for a climbing ball to slip through.
            c.zLow = height + 5;
            c.zHigh = height;
            add(c);
        }
    }
    // Where the rim of a floor hangs too high to roll onto and too low to pass
    // under, it stops the ball.
    for (const auto& [key, edge] : edges) {
        if (edge.first != 1) continue;
        const Point &from = edge.second[0], &to = edge.second[1];
        const int pieces = std::max(1, int(length(to.p - from.p) / 12));
        for (int k = 0; k < pieces; ++k) {
            const float s0 = float(k) / float(pieces), s1 = float(k + 1) / float(pieces);
            const float height = from.z + (to.z - from.z) * (s0 + s1) / 2;
            if (height <= kStepUp || height >= 2 * kBallRadius) continue;
            addCeiling(from.p + (to.p - from.p) * s0, from.p + (to.p - from.p) * s1, height, index);
        }
    }
}

void Physics::buildGrid() {
    columns_ = std::clamp(int((right_ - left_) / kCell) + 1, 1, 200);
    rows_ = std::clamp(int((bottom_ - top_) / kCell) + 1, 1, 400);
    grid_.assign(size_t(columns_) * size_t(rows_), {});
    const auto column = [&](float x) { return std::clamp(int((x - left_) / kCell), 0, columns_ - 1); };
    const auto row = [&](float y) { return std::clamp(int((y - top_) / kCell), 0, rows_ - 1); };
    for (size_t i = 0; i < colliders_.size(); ++i) {
        const Collider& c = colliders_[i];
        const float reach = kBallRadius + c.radius + 10;
        for (int y = row(std::min(c.a.y, c.b.y) - reach); y <= row(std::max(c.a.y, c.b.y) + reach); ++y)
            for (int x = column(std::min(c.a.x, c.b.x) - reach); x <= column(std::max(c.a.x, c.b.x) + reach); ++x)
                grid_[size_t(y * columns_ + x)].push_back(int(i));
    }
    floorGrid_.assign(floors_.empty() ? 0 : grid_.size(), {});
    for (size_t i = 0; i < floors_.size(); ++i) {
        const Vec2* c = floors_[i].p;
        const auto [x0, x1] = std::minmax({c[0].x, c[1].x, c[2].x});
        const auto [y0, y1] = std::minmax({c[0].y, c[1].y, c[2].y});
        for (int y = row(y0); y <= row(y1); ++y)
            for (int x = column(x0); x <= column(x1); ++x)
                floorGrid_[size_t(y * columns_ + x)].push_back(int(i));
    }
    dipGrid_.assign(dips_.empty() ? 0 : grid_.size(), {});
    for (size_t i = 0; i < dips_.size(); ++i) {
        const Vec2* c = dips_[i].p;
        const auto [x0, x1] = std::minmax({c[0].x, c[1].x, c[2].x});
        const auto [y0, y1] = std::minmax({c[0].y, c[1].y, c[2].y});
        for (int y = row(y0); y <= row(y1); ++y)
            for (int x = column(x0); x <= column(x1); ++x)
                dipGrid_[size_t(y * columns_ + x)].push_back(int(i));
    }
}

namespace {
// How far a point is from a box, squared; 0 inside it.
float outside(Vec2 lo, Vec2 hi, Vec2 p) {
    const float x = std::max({lo.x - p.x, p.x - hi.x, 0.f}), y = std::max({lo.y - p.y, p.y - hi.y, 0.f});
    return x * x + y * y;
}
}  // namespace

Physics::OnRamp Physics::locate(const Ramp& r, Vec2 p) {
    size_t best = 0;
    float nearest = 1e18f;
    for (size_t run = 0; run < r.runs.size(); ++run) {
        // Nothing in a box farther off than the nearest so far can be nearer.
        if (outside(r.runs[run].lo, r.runs[run].hi, p) > nearest) continue;
        const size_t first = run * Ramp::kRun, end = std::min(first + Ramp::kRun, r.path.size() - 1);
        for (size_t i = first; i < end; ++i) {
            const Vec2 d = p - (r.path[i] + (r.path[i + 1] - r.path[i]) * project(p, r.path[i], r.path[i + 1]));
            if (dot(d, d) < nearest) nearest = dot(d, d), best = i;
        }
    }
    const Vec2 a = r.path[best], b = r.path[best + 1];
    const float len = std::max(length(b - a), 1e-3f);
    const float raw = dot(p - a, b - a) / (len * len);
    const float along = r.along[best] + std::clamp(raw, 0.f, 1.f) * (r.along[best + 1] - r.along[best]);
    const float t = along / r.along.back();
    OnRamp o;
    o.distance = std::sqrt(nearest);
    o.centre = a + (b - a) * std::clamp(raw, 0.f, 1.f);
    o.height = r.heights[best] + (r.heights[best + 1] - r.heights[best]) * std::clamp(raw, 0.f, 1.f);
    o.half = (r.startWidth + (r.endWidth - r.startWidth) * t) / 2;
    o.tangent = (b - a) * (1 / len);
    o.slope = (r.heights[best + 1] - r.heights[best]) / std::max(r.along[best + 1] - r.along[best], 1e-3f);
    o.beyond = (best == 0 && raw < 0) || (best + 2 == r.path.size() && raw > 1);
    return o;
}

float Physics::surfaceHeight(const std::string& surface, Vec2 at) const {
    if (surface.empty()) return 0;
    for (const Item& it : table_.items) {
        if (it.name != surface) continue;
        if (it.type == ItemType::Wall) return it.heightTop;
        if (it.type != ItemType::Ramp) return 0;
        Ramp r;
        std::vector<int> source;
        r.path = spline(it.points, false, 8, &source);
        if (r.path.size() < 2) return 0;
        r.along = {0};
        for (size_t i = 1; i < r.path.size(); ++i)
            r.along.push_back(r.along.back() + length(r.path[i] - r.path[i - 1]));
        r.heights = rampHeights(it, r.path, source);
        r.startWidth = r.endWidth = 1;
        return locate(r, at).height;
    }
    return 0;
}

bool Physics::meshFloor(Vec2 p, float below, float& height, Vec2& rise) const {
    if (floorGrid_.empty()) return false;
    const int column = std::clamp(int((p.x - left_) / kCell), 0, columns_ - 1);
    const int row = std::clamp(int((p.y - top_) / kCell), 0, rows_ - 1);
    bool found = false;
    for (int i : floorGrid_[size_t(row * columns_ + column)]) {
        const Floor& f = floors_[size_t(i)];
        const Vec2 u = f.p[1] - f.p[0], v = f.p[2] - f.p[0], d = p - f.p[0];
        const float det = u.x * v.y - u.y * v.x;
        const float a = (d.x * v.y - d.y * v.x) / det, b = (u.x * d.y - u.y * d.x) / det;
        if (a < -0.001f || b < -0.001f || a + b > 1.001f) continue;
        const float uz = f.z[1] - f.z[0], vz = f.z[2] - f.z[0];
        const float z = f.z[0] + a * uz + b * vz;
        if (z > below || (found && z <= height) || dropped_[size_t(f.item)] || off_[size_t(f.item)]) continue;
        found = true;
        height = z;
        rise = {(uz * v.y - vz * u.y) / det, (vz * u.x - uz * v.x) / det};
    }
    return found;
}

float Physics::floorAt(Vec2 p, float below) const {
    float floor = 0;
    float mesh;
    Vec2 rise;
    if (meshFloor(p, below, mesh, rise)) floor = std::max(floor, mesh);
    for (const Platform& f : platforms_) {
        if (f.height <= floor || f.height > below || dropped_[size_t(f.item)] || off_[size_t(f.item)]) continue;
        bool inside = false;
        for (size_t i = 0, j = f.outline.size() - 1; i < f.outline.size(); j = i++) {
            const Vec2 a = f.outline[i], b = f.outline[j];
            if ((a.y > p.y) != (b.y > p.y) && p.x < a.x + (b.x - a.x) * (p.y - a.y) / (b.y - a.y))
                inside = !inside;
        }
        if (inside) floor = f.height;
    }
    return floor;
}

// Keeps the ball on its ramp, moves it onto one, or lets it fall.
void Physics::followRamps(Ball& ball) {
    if (ball.ramp >= 0) {
        const Ramp& r = ramps_[size_t(ball.ramp)];
        const OnRamp o = locate(r, ball.pos);
        if (!off_[size_t(r.item)] && !o.beyond && o.distance <= o.half + 10) {
            ball.z = o.height;
            const float pull = -kRampGravity * o.slope / std::sqrt(1 + o.slope * o.slope);
            ball.vel = ball.vel + o.tangent * (pull * kStep);
            return;
        }
        ball.ramp = -1;
        ball.vz = 0;
    }
    const float before = ball.z;
    float surface;
    Vec2 rise;
    if (ball.under && meshFloor(ball.pos, ball.z + kStepUp, surface, rise) && surface < -5 &&
        surface >= ball.z - kStepUp) {
        ball.z = surface;
        ball.vel = ball.vel + rise * (-kRampGravity * kStep / std::sqrt(1 + dot(rise, rise)));
    }
    // Rolling on a model's floor: up it, down it, and pulled back by its slope.
    if (!ball.under && ball.z >= 0 && ball.vz <= 0 && ball.vz >= -kHardLanding &&
        meshFloor(ball.pos, ball.z + kStepUp, surface, rise) && surface > 0.5f && surface >= ball.z - kLip * 2) {
        ball.z = surface;
        ball.vz = 0;
        ball.thrown = false;
        ball.vel = ball.vel + rise * (-kRampGravity * kStep / std::sqrt(1 + dot(rise, rise)));
    } else if (ball.z > 0) {
        ball.vz -= (ball.thrown ? kAirFall : kFall) * kStep;
        const float floor = floorAt(ball.pos, before + kLip);
        ball.z = std::max(floor, ball.z + ball.vz * kStep);
        if (ball.z > kGlass && ball.vz > 0) ball.z = kGlass, ball.vz = 0;
        if (ball.z <= floor) {
            // Dropping onto the playfield takes most of the speed out of a ball.
            if (ball.vz < -kHardLanding) ball.vel = ball.vel * 0.3f;
            ball.vz = 0;
            ball.thrown = false;
        }
    }
    for (size_t i = 0; i < ramps_.size(); ++i) {
        const Ramp& r = ramps_[i];
        if (off_[size_t(r.item)]) continue;
        if (r.lowest > before + kStepUp) continue;
        if (ball.vz > 0) continue;  // on the way up it passes; it lands coming down
        const float reach = std::max(r.startWidth, r.endWidth) / 2 + kBallRadius;
        if (outside(r.box.lo, r.box.hi, ball.pos) > reach * reach) continue;  // nowhere near it
        const OnRamp o = locate(r, ball.pos);
        // A ball dropping out of the air is caught if any part of it meets the
        // rails; one rolling up to a ramp has to be on it.
        if (o.beyond || o.distance > o.half + (ball.thrown ? kBallRadius : 0)) continue;
        if (o.height <= before + kStepUp && o.height >= ball.z - 5) {
            ball.ramp = int(i);
            if (ball.thrown) {  // it settles between them and loses most of its speed
                const float along = ball.vel.x * o.tangent.x + ball.vel.y * o.tangent.y;
                ball.vel = o.tangent * (0.3f * along);
                const Vec2 off = ball.pos - o.centre;
                if (o.distance > o.half) ball.pos = o.centre + off * (o.half / o.distance);
            }
            ball.thrown = false;
            ball.z = o.height;
            ball.vz = 0;
            return;
        }
    }
}

void Physics::resetBall() {
    Ball ball;
    ball.pos = spawn_;
    ball.id = nextId_++;
    balls_.assign(1, ball);
    pull_ = 0;
}

void Physics::setFlippers(bool left, bool right) {
    for (Flipper& f : flippers_) f.engaged = f.left ? left : right;
}

void Physics::setFlipper(int item, bool engaged) {
    for (Flipper& f : flippers_)
        if (f.item == item) f.engaged = engaged;
}

void Physics::setPlunger(bool held) {
    if (plungerHeld_ && !held) {
        for (Ball& ball : balls_) {
            const bool resting = std::fabs(ball.pos.x - plunger_.x) < std::max(plungerWidth_, 2 * kBallRadius) &&
                                 plunger_.y - ball.pos.y > 0 && plunger_.y - ball.pos.y < kBallRadius + 15 + travel_;  // it springs forward that far
            if (hasPlunger_ && resting && ball.heldBy < 0)
                ball.vel.y = -(kMinPlunge + (kMaxPlunge - kMinPlunge) * pull_) *
                             std::clamp(std::sqrt(std::max(fireSpeed_ * momentum_, 0.f)) / 100, 0.9f, 1.15f);
        }
        pull_ = 0;
    }
    plungerHeld_ = held;
}

void Physics::setFlipperStrength(int item, float strength) { tuneFlipper(item, "strength", strength); }

void Physics::tuneFlipper(int item, const std::string& name, float value) {
    for (Flipper& f : flippers_) {
        if (f.item != item) continue;
        if (name == "strength") f.strength = value;
        else if (name == "mass") f.mass = value;
        else if (name == "return") f.returnStrength = value;
        else if (name == "rampup") f.rampUp = value;
        else if (name == "endangle") f.up = value;
        else if (name == "elasticity") f.elasticity = value;
        else if (name == "elasticityfalloff") f.falloff = value;
        else if (name == "friction") f.friction = value;
        else if (name == "eostorque") f.torqueDamping = value;
        else if (name == "eostorqueangle") f.dampingAngle = value;
        f.upSpeed = kFlipperUp * flipperFactor(f.strength, f.mass);
        f.downSpeed = kFlipperDown * std::clamp(std::sqrt(std::max(f.returnStrength, 0.f) / kUsualReturn), 0.7f, 1.3f);
    }
}

Surface Physics::surfaceOf(const Item& it) const {
    if (!it.ownPhysics && !it.physicsMaterial.empty()) {
        const auto found = table_.surfaces.find(it.physicsMaterial);
        if (found != table_.surfaces.end()) return found->second;
    }
    return {it.elasticity, it.falloff, it.friction};
}

// Gives everything the ball can hit the bounce and grip the table asks for.
void Physics::applySurfaces() {
    for (Collider& c : colliders_) {
        if (c.item < 0) continue;
        const Item& it = table_.items[size_t(c.item)];
        if (it.type == ItemType::Gate) continue;
        c.scatter = it.scatter * difficulty_ * kDegrees;
        if (it.type == ItemType::Bumper) continue;
        const Surface s = surfaceOf(it);
        // A surface both springy and grippy is rubber, whatever it is built as.
        if (it.type == ItemType::Rubber || (s.elasticity > 0.6f && s.friction >= 0.5f))
            c.restitution = std::clamp(s.elasticity, 0.3f, 0.9f);
        else if (it.type == ItemType::HitTarget)
            c.restitution = std::clamp(s.elasticity, 0.3f, 0.6f);
        else
            c.restitution = std::clamp(s.elasticity, 0.05f, 0.35f);
        c.falloff = std::max(s.falloff, 0.f);
        c.friction = std::max(s.friction, 0.f);
    }
}

void Physics::rollOverDips(Ball& ball) {
    if (dipGrid_.empty()) return;
    const int column = std::clamp(int((ball.pos.x - left_) / kCell), 0, columns_ - 1);
    const int row = std::clamp(int((ball.pos.y - top_) / kCell), 0, rows_ - 1);
    for (int i : dipGrid_[size_t(row * columns_ + column)]) {
        const Floor& f = dips_[size_t(i)];
        const Vec2 u = f.p[1] - f.p[0], v = f.p[2] - f.p[0], d = ball.pos - f.p[0];
        const float det = u.x * v.y - u.y * v.x;
        const float a = (d.x * v.y - d.y * v.x) / det, b = (u.x * d.y - u.y * d.x) / det;
        if (a < 0 || b < 0 || a + b > 1) continue;
        const float uz = f.z[1] - f.z[0], vz = f.z[2] - f.z[0];
        const Vec2 rise{(uz * v.y - vz * u.y) / det, (vz * u.x - uz * v.x) / det};
        const float steep = length(rise);
        const float pull = std::min(kRampGravity * steep * 5 / 7, kDipPull * gravity_);
        ball.vel = ball.vel - rise * (pull / steep * kStep);
        return;
    }
}

void Physics::setOpen(int item, bool open) {
    if (table_.items[size_t(item)].type != ItemType::Gate) return;
    open_[size_t(item)] = open;
    Swing& s = swings_[item];
    s.angle = open ? 90 : std::min(s.angle, 89.f);
    s.speed = 0;
}

void Physics::setThreshold(int item, float threshold) {
    for (Collider& c : colliders_)
        if (c.item == item && c.kick > 0) c.threshold = threshold * 100;
}

void Physics::setBumperForce(int item, float force) {
    if (table_.items[size_t(item)].type != ItemType::Bumper) return;
    for (Collider& c : colliders_)
        if (c.item == item) c.kick = kBumperKick * bumperFactor(force);
}

float Physics::swingAngle(int item) const {
    const auto found = swings_.find(item);
    return found == swings_.end() ? 0 : found->second.angle;
}

void Physics::firePlunger() {
    if (!plungerHeld_) {
        plungerHeld_ = true;
        pull_ = 1;
    }
    setPlunger(false);
}

Ball* Physics::findBall(int id) {
    for (Ball& b : balls_)
        if (b.id == id) return &b;
    return nullptr;
}

int Physics::createBall(int item) {
    const Item& it = table_.items[size_t(item)];
    Ball ball;
    ball.pos = spawn_;
    ball.id = nextId_++;
    if (it.type == ItemType::Kicker) {
        ball.pos = it.center;
        ball.heldBy = item;
        ball.z = heights_[size_t(item)];
    }
    balls_.push_back(ball);
    return ball.id;
}

void Physics::destroyBall(int item) {
    for (size_t i = 0; i < balls_.size(); ++i)
        if (balls_[i].heldBy == item) {
            balls_.erase(balls_.begin() + long(i));
            // Other kickers remove balls to move them elsewhere.
            std::string name = table_.items[size_t(item)].name;
            for (char& ch : name) ch = char(std::tolower(static_cast<unsigned char>(ch)));
            if (name.find("drain") != std::string::npos) ++drains_;
            return;
        }
}

void Physics::kick(int item, float degrees, float speed, float incline) {
    for (Ball& b : balls_)
        if (b.heldBy == item) {
            b.heldBy = -1;
            b.leaving = item;
            if (b.under) b.under = false, b.z = 0;  // popped back up
            b.vel = polar({0, 0}, degrees, speed * 100 * std::cos(incline));
            b.vz = speed * 100 * std::sin(incline);
            b.thrown = b.vz > kThrown;
            if (b.vz > 0) b.z = std::max(b.z, 0.01f);  // off the playfield
            // Let go without a push: this is how a table places a captive ball.
            b.captive = std::fabs(speed) <= 1;
            b.home = b.pos;
            return;
        }
}

int Physics::ballCount(int item) const {
    // A switch in the playfield has the balls that are on it now.
    for (const Zone& zone : zones_)
        if (zone.item == item && zone.type == ItemType::Trigger)
            return int(std::count_if(balls_.begin(), balls_.end(), [&](const Ball& b) {
                if (b.under && !zone.catches && zone.z > -kBallRadius) return false;
                return std::fabs(b.z - zone.z) < 30 && length(b.pos - zone.a) < zone.radius;
            }));
    return int(std::count_if(balls_.begin(), balls_.end(), [&](const Ball& b) { return b.heldBy == item; }));
}

void Physics::moveFlipper(int item, Vec2 center) {
    for (Flipper& f : flippers_)
        if (f.item == item) f.center = center;
}

void Physics::nudge(float degrees, float force) {
    // The cabinet moves one way, so the balls appear to move the other.
    for (Ball& b : balls_)
        if (b.heldBy < 0) b.vel = b.vel + polar({0, 0}, degrees + 180, force * 60);
}

void Physics::emit(Event::Type type, int item, int ball) {
    if (item < 0) return;
    if (type == Event::Hit || type == Event::Slingshot) {  // one contact spans many steps
        long& until = quiet_[{item * 4 + type, ball}];
        if (steps_ < until) return;
        until = steps_ + 60;
    }
    events_.push_back({type, item, ball});
}

void Physics::step() {
    ++steps_;
    if (plungerHeld_) {
        // A script that changes the speed changes the time in proportion.
        const float slower = tablePull_ > 0 && pullSpeed_ > 0 ? tablePull_ / pullSpeed_ : 1;
        pull_ = std::min(1.f, pull_ + kStep / std::clamp(kPullTime * slower, 0.3f, 6.f));
    }

    for (Flipper& f : flippers_) {
        const float target = f.engaged ? f.up : f.rest;
        // The coil takes hold gradually, if the table says so.
        const float full = f.engaged ? f.upSpeed : f.downSpeed;
        const float taking = std::clamp(f.rampUp, 0.f, 5.f) * kCoilRamp;
        if (f.speed * (target - f.angle) <= 0) f.rate = 0;
        f.rate = f.engaged && taking > 0 ? std::min(full, f.rate + full * kStep / taking) : full;
        const float limit = f.rate * kStep;
        const float move = std::clamp(target - f.angle, -limit, limit);
        f.angle += move;
        f.speed = move / kStep;
    }

    for (auto& [item, s] : swings_) {
        if (open_[size_t(item)] || (s.angle == 0 && s.speed == 0)) continue;
        s.angle += s.speed * kStep;
        if (s.spins) {  // turns freely and slows
            s.angle = std::fmod(s.angle + 360, 360.f);
            s.speed *= 1 - 1.2f * kStep;
            // At rest it hangs straight.
            if (std::fabs(s.speed) < 90 && (s.angle < 2 || s.angle > 358)) s.angle = s.speed = 0;
            else if (std::fabs(s.speed) < 90) s.speed = s.angle < 180 ? -90.f : 90.f;
        } else {  // a flap that falls shut
            s.speed -= 900 * kStep;
            if (s.angle >= 90) s.angle = 90, s.speed = std::min(s.speed, 0.f);
            if (s.angle <= 0) s.angle = s.speed = 0;
        }
    }

    for (Ball& ball : balls_) {
        if (ball.heldBy < 0) stepBall(ball);
        searchFor(ball);
    }

    // Balls bounce off each other (equal masses).
    for (size_t i = 0; i < balls_.size(); ++i)
        for (size_t j = i + 1; j < balls_.size(); ++j) {
            Ball &a = balls_[i], &b = balls_[j];
            if (a.heldBy >= 0 || b.heldBy >= 0) {
                // Below the playfield, where balls queue, a held one stands in the way.
                Ball& loose = a.heldBy >= 0 ? b : a;
                const Ball& fixed = a.heldBy >= 0 ? a : b;
                const Vec2 away = loose.pos - fixed.pos;
                const float gap = length(away);
                if (loose.heldBy < 0 && loose.under && gap < 2 * kBallRadius && gap > 0 &&
                    std::fabs(a.z - b.z) < 2 * kBallRadius)
                    bounce(loose, away * (1 / gap), 2 * kBallRadius - gap, {0, 0}, 0.3f, 0, 0);
                continue;
            }
            const Vec2 d = b.pos - a.pos;
            const float distance = length(d);
            if (distance >= 2 * kBallRadius || distance <= 0 || std::fabs(a.z - b.z) >= 2 * kBallRadius) continue;
            const Vec2 n = d * (1 / distance);
            const Vec2 push = n * (kBallRadius - distance / 2);
            a.pos = a.pos - push;
            b.pos = b.pos + push;
            const float approach = dot(b.vel - a.vel, n);
            if (approach < 0) {
                a.vel = a.vel + n * (0.95f * approach);
                b.vel = b.vel - n * (0.95f * approach);
            }
        }

    bool lost = false;
    for (size_t i = 0; i < balls_.size();) {
        const Vec2 p = balls_[i].pos;
        // Fallen out of the front, or broken geometry has let it escape.
        if (!(p.y <= bottom_ + kBallRadius && p.x > left_ - 100 && p.x < right_ + 100 && p.y > top_ - 100)) {
            balls_.erase(balls_.begin() + long(i));
            lost = true;
        } else {
            ++i;
        }
    }
    if (lost && !scripted_) {
        ++drains_;
        resetBall();
    }
}

// Turns the ball by what it has just rolled and by its side spin.
void Physics::roll(Ball& ball, Vec2 moved) {
    ball.spin *= 1 - kSpinFade * kStep;
    const float turn[3] = {-moved.y / kBallRadius, moved.x / kBallRadius, ball.spin * kStep / kBallRadius};
    for (auto& axis : ball.turned) {
        // A small turn each step: add the cross product, then keep the length.
        const float next[3] = {axis[0] + turn[1] * axis[2] - turn[2] * axis[1],
                               axis[1] + turn[2] * axis[0] - turn[0] * axis[2],
                               axis[2] + turn[0] * axis[1] - turn[1] * axis[0]};
        const float size = std::sqrt(next[0] * next[0] + next[1] * next[1] + next[2] * next[2]);
        for (int k = 0; k < 3; ++k) axis[k] = next[k] / size;
    }
}

void Physics::stepBall(Ball& ball) {
    ball.vel.y += gravity_ * kStep;
    ball.vel = ball.vel * (1 - kDamping * kStep);
    const float speed = length(ball.vel);
    if (speed > kMaxSpeed) ball.vel = ball.vel * (kMaxSpeed / speed);
    // Rolling friction, on whatever the ball is rolling on.
    if (ball.vz == 0 && !ball.thrown) {
        const float now = length(ball.vel);
        if (now > 0) ball.vel = ball.vel * (std::max(0.f, now - kRolling * kStep) / now);
    }
    const Vec2 from = ball.pos;
    ball.pos = ball.pos + ball.vel * kStep;

    followRamps(ball);
    if (!ball.under && ball.ramp < 0 && ball.z < 0.5f) rollOverDips(ball);
    roll(ball, ball.pos - from);
    const int column = std::clamp(int((ball.pos.x - left_) / kCell), 0, columns_ - 1);
    const int row = std::clamp(int((ball.pos.y - top_) / kCell), 0, rows_ - 1);
    for (int i : grid_[size_t(row * columns_ + column)]) {
        const Collider& c = colliders_[size_t(i)];
        if (ball.z >= c.zHigh - kLip || ball.z + 2 * kBallRadius <= c.zLow) continue;
        // A ball thrown up out of a hole clears the sides of the shaft it is in.
        if (c.item >= 0 && (c.item == ball.passing || ball.vz > kThrown)) continue;
        // Coming down from a throw, it drops between a ramp's rails.
        if (ball.thrown && c.item >= 0 && table_.items[size_t(c.item)].type == ItemType::Ramp) continue;
        if (c.item < 0 || (!dropped_[size_t(c.item)] && !off_[size_t(c.item)] && !open_[size_t(c.item)])) collide(ball, c);
    }
    for (const Flipper& f : flippers_)
        if (std::fabs(ball.z - f.z) < kBallRadius) collide(ball, f);
    if (ball.passing >= 0 && !overlaps(ball, ball.passing)) ball.passing = -1;

    for (size_t z = 0; z < zones_.size(); ++z) {
        const Zone& zone = zones_[z];
        const bool level = std::fabs(ball.z - zone.z) < 30;
        if (zone.type == ItemType::Gate || zone.type == ItemType::Spinner) {
            const auto side = [](Vec2 a, Vec2 b, Vec2 p) {
                return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
            };
            if (level && (side(zone.a, zone.b, from) < 0) != (side(zone.a, zone.b, ball.pos) < 0) &&
                (side(from, ball.pos, zone.a) < 0) != (side(from, ball.pos, zone.b) < 0))
            {
                emit(zone.type == ItemType::Gate ? Event::Hit : Event::Spin, zone.item, ball.id);
                Swing& s = swings_[zone.item];
                const float pace = std::min(length(ball.vel), 2000.f);
                s.speed = s.spins ? (side(zone.a, zone.b, from) < 0 ? pace : -pace) : 120 + pace * 0.25f;
            }
            continue;
        }
        // Playfield things are overhead to a ball below it.
        if (ball.under && !zone.catches && zone.z > -kBallRadius) continue;
        // Most are nowhere near: told without measuring the distance.
        const bool inside = (level || (ball.under && zone.catches)) && std::fabs(ball.pos.x - zone.a.x) < zone.radius &&
                            std::fabs(ball.pos.y - zone.a.y) < zone.radius && length(ball.pos - zone.a) < zone.radius;
        // Only a trigger minds whether the ball was in it before.
        bool* const was = zone.type == ItemType::Trigger ? &inside_[{ball.id, int(z)}] : nullptr;
        if (zone.type == ItemType::Trigger) {
            if (inside != *was) emit(inside ? Event::Hit : Event::UnHit, zone.item, ball.id);
        } else if (inside && ball.leaving != zone.item && !disabled_[size_t(zone.item)] &&
                   (zone.depth < 0 || ballCount(zone.item) == 0)) {  // a kicker holds one ball
            if (scripted_ && zone.depth < 0) {  // through the hole
                ball.under = true;
                ball.z = zone.depth;
                ball.vz = 0;
                ball.ramp = -1;
                ball.vel = ball.vel * 0.3f;
                emit(Event::Hit, zone.item, ball.id);
            } else if (scripted_) {
                ball.pos = zone.a;
                ball.vel = {0, 0};
                ball.heldBy = zone.item;
                if (!ball.under) ball.z = zone.z;
                ball.vz = 0;
                ball.ramp = -1;
                emit(Event::Hit, zone.item, ball.id);
            } else {
                ball.pos.y = bottom_ + 2 * kBallRadius;  // drain
            }
        } else if (!inside && ball.leaving == zone.item) {
            ball.leaving = -1;
            emit(Event::UnHit, zone.item, ball.id);
        }
        if (was) *was = inside;
        if (ball.heldBy >= 0) break;
    }
}

void Physics::collide(Ball& ball, const Collider& c) {
    const float reach = kBallRadius + c.radius;
    // Cheap rejection first: nearly every collider is far from the ball.
    if (ball.pos.x < std::min(c.a.x, c.b.x) - reach || ball.pos.x > std::max(c.a.x, c.b.x) + reach ||
        ball.pos.y < std::min(c.a.y, c.b.y) - reach || ball.pos.y > std::max(c.a.y, c.b.y) + reach)
        return;
    const Vec2 closest = c.a + (c.b - c.a) * project(ball.pos, c.a, c.b);
    const Vec2 away = ball.pos - closest;
    const float distance = length(away);
    if (distance >= reach || distance <= 0 || dot(away, c.face) < 0) return;
    bool kicked = false;
    const float impact = bounce(ball, away * (1 / distance), reach - distance, {0, 0}, c.restitution,
                                c.item >= 0 && kickOff_[size_t(c.item)] ? 0.f : c.kick, c.threshold, &kicked,
                                c.falloff, c.friction, c.scatter);
    if (c.item < 0) return;
    // Nothing on a real table is exactly level: a ball come to rest on top of a
    // flat edge, straight across the slope, slowly rolls off one end of it. A
    // captive ball is meant to stay.
    if (!ball.captive && away.y < -0.999f * distance && std::fabs(ball.vel.x) < kTipSpeed && std::fabs(ball.vel.y) < kTipSpeed)
        ball.vel.x += (c.item % 2 ? kTipPull : -kTipPull) * kStep;
    const Item& it = table_.items[size_t(c.item)];
    if (it.type == ItemType::Bumper) {
        if (kicked) emit(Event::Hit, c.item, ball.id);
        return;
    }
    if (kicked) emit(Event::Slingshot, c.item, ball.id);
    const bool hard = impact > std::max(60.f, it.hitThreshold * 100);
    // Hit targets of the drop kind fall by themselves. A wall that can drop is
    // the script's to drop: many tables also mark ball guides and rubber posts so.
    const bool target = it.hasHitEvent || it.type == ItemType::HitTarget;
    if (hard && it.droppable && it.type == ItemType::HitTarget)
        dropped_[size_t(c.item)] = true;
    if (hard && target) emit(Event::Hit, c.item, ball.id);
}

void Physics::collide(Ball& ball, const Flipper& f) {
    const Vec2 tip = f.tip();
    const float t = project(ball.pos, f.center, tip);
    const Vec2 closest = f.center + (tip - f.center) * t;
    const float reach = kBallRadius + f.baseRadius + (f.endRadius - f.baseRadius) * t;
    const Vec2 away = ball.pos - closest;
    const float distance = length(away);
    if (distance >= reach || distance <= 0) return;
    // Velocity of the rubber where it touches: rotation about the pivot.
    const Vec2 arm = closest - f.center;
    const float omega = f.speed * kDegrees;
    float spring = std::clamp(0.4f * f.elasticity, 0.15f, 0.45f);
    // Held at the end of its stroke the coil eases off, and the flipper gives.
    if (f.engaged && f.speed == 0 && std::fabs(f.angle - f.up) <= f.dampingAngle)
        spring *= 0.6f + 0.4f * std::clamp(f.torqueDamping, 0.f, 1.f);
    bounce(ball, away * (1 / distance), reach - distance, {-arm.y * omega, arm.x * omega}, spring, 0, 0, nullptr,
           std::max(f.falloff, 0.f), f.friction, f.scatter);
}

float Physics::bounce(Ball& ball, Vec2 n, float depth, Vec2 surface, float restitution, float kick,
                      float threshold, bool* kicked,
                      float falloff, float friction, float scatter) {
    ball.pos = ball.pos + n * depth;
    const float approach = dot(ball.vel - surface, n);
    if (approach >= 0) return 0;
    // Slow contacts do not bounce, so a resting or rolling ball stays put.
    const float e = approach > -60 ? 0.f : restitution / (1 + falloff * -approach / kFalloffSpeed);
    ball.vel = ball.vel - n * ((1 + e) * approach);
    // The surface drags at the ball, trading some speed along it for spin. A
    // solid ball gives up two sevenths of the slip to stop it altogether.
    const Vec2 along{-n.y, n.x};
    const float slip = dot(ball.vel - surface, along) - ball.spin;
    // Only a knock grips: a ball resting on a wall or rolling along it is free.
    const float grip = kGrip * std::clamp(friction / 0.3f, 0.1f, 2.5f);
    const float most = approach < -kKnock ? grip * (1 + e) * -approach : 0.f;
    const float change = std::clamp(-slip * 2 / 7, -most, most);
    ball.vel = ball.vel + along * change;
    ball.spin -= change * 5 / 2;
    // Real parts are not true: a knock leaves a little off the mirror angle. The
    // same play gives the same strays, so a fault can be found again.
    // Not for one the ball search is working loose: its knocks are aimed.
    if (scatter > 0 && approach < -kKnock && ball.searches == 0) {
        const uint32_t mixed = (uint32_t(steps_) ^ (uint32_t(ball.id) << 20)) * 2246822519u;
        const float turn = scatter * (float(mixed >> 16) / 32767.5f - 1);
        const Vec2 v{ball.vel.x * std::cos(turn) - ball.vel.y * std::sin(turn),
                     ball.vel.x * std::sin(turn) + ball.vel.y * std::cos(turn)};
        if (dot(v, n) > 0) ball.vel = v;  // never back into what it struck
    }
    if (kick > 0 && -approach > threshold) {
        const float outward = dot(ball.vel, n);
        if (outward < kick) ball.vel = ball.vel + n * (kick - outward);
        // Without this a ball can land square on the spot that kicked it, for ever.
        const float turn = kKickScatter * kDegrees * (float((uint32_t(steps_) * 2654435761u) >> 16) / 32767.5f - 1);
        ball.vel = {ball.vel.x * std::cos(turn) - ball.vel.y * std::sin(turn),
                    ball.vel.x * std::sin(turn) + ball.vel.y * std::cos(turn)};
        if (kicked) *kicked = true;
    }
    return -approach;
}
