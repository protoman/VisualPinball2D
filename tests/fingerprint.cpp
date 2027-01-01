// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// Prints a fingerprint of everything read from a table. It depends only on the
// values, not on how the machine lays them out, so two machines that read a
// table alike print the same: tools/test-bigendian.sh relies on that.
#include "table.hpp"
#include <cstdio>
#include <cstring>

namespace {
uint64_t sum = 1469598103934665603u;
void add(uint64_t v) {
    for (int i = 0; i < 8; ++i) sum = (sum ^ ((v >> (8 * i)) & 0xff)) * 1099511628211u;
}
void add(float v) {
    uint32_t bits;
    std::memcpy(&bits, &v, 4);
    add(uint64_t(bits));
}
template <typename Bytes> void addBytes(const Bytes& b) {
    add(uint64_t(b.size()));
    for (auto c : b) add(uint64_t(uint8_t(c)));
}
template <typename... T> void all(const T&... v) { (add(v), ...); }
// long long: "long" differs in size between machines.
void flags(std::initializer_list<long long> v) { for (long long x : v) add(uint64_t(x)); }

void report(const char* what) {
    std::printf(" %s %016llx", what, static_cast<unsigned long long>(sum));
    sum = 1469598103934665603u;
}
}

int main(int, char** argv) {
    const Table t = loadTable(argv[1]);
    all(t.left, t.top, t.right, t.bottom, t.slope, t.difficulty);
    addBytes(t.playfieldImage); addBytes(t.playfield.bytes()); addBytes(t.script); addBytes(t.name);
    report("table");
    for (const Item& i : t.items) {
        flags({static_cast<long long>(i.type), i.ownPhysics, i.additive, i.unseen, i.fallThrough, i.twoWay, i.collidable, i.toy,
               i.blinkInterval, i.hasHitEvent, i.droppable, i.startsDropped, i.enabled, i.timerEnabled,
               i.timerInterval, static_cast<long long>(i.color), static_cast<long long>(i.color2), i.bulb, i.visible, i.shape, i.wrapImage});
        all(i.center.x, i.center.y, i.radius, i.length, i.rotation, i.startAngle, i.endAngle, i.baseRadius,
            i.endRadius, i.width, i.widthEnd, i.heightBottom, i.heightTop, i.elasticity, i.falloff, i.friction,
            i.returnStrength, i.rampUp, i.torqueDamping, i.dampingAngle, i.wallLeft, i.wallRight, i.wireSpan,
            i.slingForce, i.slingThreshold, i.strength, i.force, i.fireSpeed, i.momentum, i.pullSpeed, i.scatter,
            i.stroke, i.parkPosition, i.hitThreshold, i.lightState, i.intensity, i.fadeUp, i.fadeDown, i.z,
            i.decalHeight, i.alpha, i.size[0], i.size[1], i.size[2]);
        for (float v : i.rotTra) add(v);
        for (const ControlPoint& p : i.points) { all(p.pos.x, p.pos.y, p.z); flags({p.smooth, p.slingshot}); }
        for (const std::string* s : {&i.name, &i.physicsMaterial, &i.blinkPattern, &i.image, &i.material,
                                     &i.rubberMaterial, &i.surface})
            addBytes(*s);
    }
    report("items");
    for (const Item& i : t.items) {
        for (const MeshVertex& v : i.mesh.vertices) all(v.x, v.y, v.z, v.nx, v.ny, v.nz, v.u, v.v);
        for (uint32_t n : i.mesh.indices) add(uint64_t(n));
        for (const auto& f : i.frames)
            for (const FrameVertex& v : f) all(v.x, v.y, v.z, v.nx, v.ny, v.nz);
    }
    report("meshes");
    for (const auto& [name, m] : t.materials) { addBytes(name); add(uint64_t(m.color)); add(m.opacity); }
    for (const auto& [name, s] : t.surfaces) { addBytes(name); all(s.elasticity, s.falloff, s.friction); }
    for (const Collection& c : t.collections) {
        addBytes(c.name); flags({c.fireEvents});
        for (const std::string& n : c.items) addBytes(n);
    }
    report("materials");
    for (const auto& [name, data] : t.images) { addBytes(name); addBytes(data.bytes()); }
    for (const auto& [name, data] : t.sounds) { addBytes(name); addBytes(data.bytes()); }
    report("files");
    std::printf("\n");
}
