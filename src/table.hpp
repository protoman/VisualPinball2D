// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// The parts of a .vpx table that a 2D player needs. Units are VP units, y down.
#pragma once
#include <functional>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

enum class ItemType : int {
    Wall = 0, Flipper = 1, Timer = 2, Plunger = 3, TextBox = 4, Bumper = 5, Trigger = 6,
    Light = 7, Kicker = 8, Decal = 9, Gate = 10, Spinner = 11, Ramp = 12,
    Reel = 17,  // mechanical score counter
    Primitive = 19, Flasher = 20, Rubber = 21, HitTarget = 22
};

struct Vec2 { float x = 0, y = 0; };
struct ControlPoint { Vec2 pos; bool smooth = false; bool slingshot = false; float z = 0; };  // z: ramps, added height

struct MeshVertex { float x, y, z, nx, ny, nz, u, v; };  // model space, as stored
struct Mesh {
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices;
};

struct FrameVertex { float x, y, z, nx, ny, nz; };  // of an animated model

// Whether a model of this name is never drawn: the cabinet and room that are only
// there for virtual reality; the glow overlay a baked table lays per lamp over
// its base picture ("BM_"), as lamps are lit our own way; ball shadows, as we
// draw our own; light overlays, which painted normally are black sheets; and
// baked flippers, which would stand still beside the ones we move.
bool neverDrawn(const std::string& name, bool additive);

// Where a smaller copy of a table's picture may lie, made by shrink-pictures for
// machines too small for the table's own: beside the table, in the folder named
// after it with ".pictures" for ".vpx".
std::string smallerPicture(const std::string& tablePath, const std::string& image);

struct Material {
    uint32_t color = 0x00808080;  // 0x00BBGGRR
    float opacity = 1;            // only applies when the material enables it
};

// How a surface treats a ball that meets it.
struct Surface {
    float elasticity = 0.3f;  // share of the speed into it that comes back
    float falloff = 0;        // and how much less of it for harder hits
    float friction = 0.3f;    // grip, which turns speed along it into spin
};

struct Item {
    ItemType type{};
    std::string name;
    Vec2 center;
    std::vector<ControlPoint> points;
    float radius = 0;                      // bumper, kicker, trigger
    float length = 0;                      // flipper, gate, spinner
    float rotation = 0;                    // degrees: gate, spinner, hit target
    float startAngle = 0, endAngle = 0;    // flipper, degrees, 0 = up, clockwise
    float baseRadius = 0, endRadius = 0;   // flipper
    float width = 0, widthEnd = 0;         // ramp bottom/top, plunger, hit target, rubber thickness
    float heightBottom = 0, heightTop = 50; // walls and rubbers, above the playfield
    float elasticity = 0.3f;               // how much it bounces the ball,
    float falloff = 0, friction = 0.3f;    // less so for hard hits, and its grip
    std::string physicsMaterial;           // shared surface settings, by name,
    bool ownPhysics = false;               // unless the item keeps its own
    float returnStrength = 0.058f;         // flipper: of the spring that drops it,
    float rampUp = 0;                      // how gradually the coil takes hold,
    float torqueDamping = 0.75f, dampingAngle = 6;  // and how it eases off near the end
    bool additive = false;                 // primitives: adds light, so black is nothing
    bool unseen = false;                   // kickers of the invisible kind
    bool fallThrough = false;              // kickers: a hole the ball drops through
    bool twoWay = false;                   // gates; a one-way gate stops the ball coming back
    bool collidable = true;
    bool toy = false;                      // primitive the ball passes through
    float wallLeft = 0, wallRight = 0;     // ramp side wall heights
    float wireSpan = 38;                   // wire ramps: distance between the rails
    float slingForce = 80, slingThreshold = 0;
    float strength = 2500;                 // flipper
    float force = 0;                       // flipper: its mass; bumper: how hard it kicks
    float fireSpeed = 100, momentum = 100; // plunger
    float pullSpeed = 0.25f;               // plunger: how fast it is drawn back
    float scatter = 0;                     // degrees a hard bounce off it may stray either way
    int blinkInterval = 125;               // lights, ms
    float stroke = 80, parkPosition = 1.f / 6;  // plunger
    bool hasHitEvent = false, droppable = false;
    bool startsDropped = false, enabled = true;  // drop targets; kickers
    float hitThreshold = 2;                // VP velocity units (per 10 ms)
    bool timerEnabled = false;
    int timerInterval = 100;               // ms
    float lightState = 0;
    uint32_t color = 0x0000c0ff;           // 0x00BBGGRR
    uint32_t color2 = 0x0000c0ff;          // lights: colour at full strength
    float intensity = 1;                   // lights
    float fadeUp = 0, fadeDown = 0;        // lights: intensity gained or lost each ms; 0: at once
    std::string blinkPattern = "10";       // lights; some scripts keep tags here
    bool bulb = false;                     // lights: a lamp with a halo, not just an insert

    // Appearance
    bool visible = true;
    std::string image, material, rubberMaterial, surface;
    float z = 0;                           // primitives, hit targets
    float decalHeight = 0;
    int shape = 0;                         // ramp: 0 is flat, others are wire ramps
    bool wrapImage = false;                // ramp image follows the ramp, not the table
    float size[3] = {100, 100, 100};       // primitive scale
    float rotTra[9] = {};                  // primitive rotation and offset
    Mesh mesh;
    std::vector<std::vector<FrameVertex>> frames;  // the model's animation
    float alpha = 100;                     // flashers: opacity, percent
};

// A picture or sound of the table. It stays in the table's file until wanted:
// a table carries hundreds of megabytes of them.
class Asset {
public:
    Asset() = default;
    Asset(std::vector<uint8_t> bytes);  // one held in memory
    // One that fetch reads, which now is read for what is asked of it often.
    Asset(std::function<std::vector<uint8_t>()> fetch, const std::vector<uint8_t>& now);

    size_t size() const { return size_; }
    bool empty() const { return !size_; }
    const std::vector<uint8_t>& head() const { return head_; }  // its first bytes
    // Of a picture; 2048 each if its header does not say.
    int width() const { return width_; }
    int height() const { return height_; }
    // All of it; empty if it can no longer be read. Safe from any thread.
    std::vector<uint8_t> bytes() const;

private:
    void describe(const std::vector<uint8_t>& d);

    std::function<std::vector<uint8_t>()> fetch_;
    std::vector<uint8_t> head_;
    size_t size_ = 0;
    int width_ = 0, height_ = 0;
};

struct Collection {
    std::string name;
    std::vector<std::string> items;
    bool fireEvents = false;
};

struct Table {
    float left = 0, top = 0, right = 0, bottom = 0;
    float slope = 6.5f;  // tilt of the playfield, in degrees
    float difficulty = 0.2f;  // 0 to 1: how much of the parts' scatter applies
    std::string playfieldImage;            // name as stored in the table
    Asset playfield;                       // encoded file (PNG, JPEG, ...), may be empty
    std::string script;                    // VBScript source
    std::vector<Item> items;
    std::string name = "Table1";
    std::string directory = ".";  // where the file was loaded from
    std::map<std::string, Asset> images;  // used by items, by lower-case name
    std::map<std::string, Material> materials;           // by name
    std::map<std::string, Surface> surfaces;             // physics materials, by name
    std::vector<Collection> collections;
    std::map<std::string, Asset> sounds;  // audio files, by lower-case name
};

// Throws std::runtime_error if the file cannot be read.
Table loadTable(const std::string& path);
