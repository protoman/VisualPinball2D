// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// Runs a table: physics plus the table's VBScript.
#pragma once
#include <string>
#include "save.hpp"
#include <initializer_list>
#include <map>
#include <set>
#include <memory>
#include <string>
#include <vector>
#include "flex.hpp"
#include "physics.hpp"
#include "table.hpp"

enum class Key { LeftFlipper, RightFlipper, Plunger, LeftNudge, RightNudge, CenterNudge, Start, Coin, LeftMagna, RightMagna,
                 // The buttons inside a machine's coin door, and the door itself.
                 ServiceCancel, ServiceDown, ServiceUp, ServiceEnter, CoinDoor };

// A setting a table offers its player.
struct TableOption {
    std::string name;
    float min = 0, max = 1, step = 1, value = 0;
    int unit = 0;                       // 1: a share, shown as a percentage
    std::vector<std::string> literals;  // names of the values, from min up
    std::string shown() const;
};

// A request from the table script to play or stop one of the table's sounds.
struct SoundRequest {
    std::string name;       // lower case
    bool stop = false;
    int loops = 0;          // -1 repeats until stopped
    float volume = 1, pan = 0;  // pan: -1 left to 1 right
    bool reuse = false;     // adjust it if it is already playing
    bool restart = false;   // ... and start it over
    float pitch = 0;        // added to the rate it was recorded at, in Hz
    float randomPitch = 0;  // how far the rate may stray, as a share of it
    bool music = false;     // the music file, not a sound; no name sets its volume
};

// What a script tells its backglass, by number.
struct BackglassState {
    std::map<int, int> data;     // lamps and the like
    std::map<int, long> scores;  // by player, from 1
    std::map<int, uint32_t> leds;  // lit segments of each digit, numbered from 1
    std::map<std::string, unsigned> animations;  // those started, and how often
};

struct Look {
    float opacity = -1, glow = 0;  // opacity below 0: as the table has it
    uint32_t color = 0xffffff;     // a model's tint, 0x00BBGGRR
};
struct Flash {
    float strength = 0;
    uint32_t color = 0;
    Vec2 shift{};    // how far the script has moved it
    float lift = 0;  // and raised it
    float turn = 0;    // degrees it has turned it
    float squash = 1;  // and how much shorter tipping it makes it look
};

class Game {
public:
    // Plays without a script if the table has none or useScript is false.
    // What the table saves is kept in saveFile; nowhere if it is empty.
    explicit Game(const Table& table, bool useScript = true, std::string saveFile = {},
                  bool backglass = false);  // the table has one to show
    ~Game();
    void step();  // one Physics::kStep
    void frame();  // one is about to be drawn: timers that run once a frame are due
    void key(Key key, bool down);
    void newBall();

    std::vector<SoundRequest> takeSounds();
    void musicEnded();  // tells the script its music is over
    const std::vector<TableOption>& options() const;
    // One step up or down, going round at the ends; the script is told, and it
    // is remembered.
    void changeOption(size_t index, int steps);
    const BackglassState& backglass() const { return backglass_; }
    const FlexScreen* screen() const;  // the script's own display, or null
    bool romRunning() const;  // PinMAME is running the machine's program
    // Why a machine's table is played with basic rules instead; empty if it is not.
    const std::string& missingRom() const { return missing_; }
    void pause(bool on);
    // Lines for the score display.
    std::vector<std::string> display() const;
    // Tables without a game of their own (no start or coin key in the script)
    // get one: three balls and points for what the ball hits.
    static constexpr int kBalls = 3;
    bool scripted() const { return script_ != nullptr; }  // the table's script is running
    bool houseRules() const { return houseRules_; }
    bool over() const { return ball_ > kBalls; }
    int ball() const { return ball_; }
    long score() const { return score_; }
    long best() const { return save_.scores.empty() ? 0 : save_.scores.front(); }

    Physics& physics() { return *physics_; }
    bool lit(int item) const;
    float brightness(int item) const;  // of a lit lamp, 0 to 1
    float swing(int item) const;       // degrees, of a gate or spinner
    Look look(int item) const;         // how the script has faded or lit a part
    Flash flash(int item) const;       // of a flasher
    Vec2 shift(int item) const;        // how far the script has moved a lamp
    float struck(int item) const;      // how much of a hit bumper's shake is left, 1 to 0
    // How often the script has moved a model, and the item as it now stands.
    unsigned moves(int item) const;
    void pose(Item& item, int index) const;
    // How far the launch key has been held, 0 to 1, whatever the table does with it.
    float launchPull() const;
    // A lamp's colours, 0x00BBGGRR, which the script may change.
    uint32_t lampColor(int item, bool full) const;
    // What the script has shown or hidden. An item becomes "changed" the first
    // time that differs from the table file, and stays so.
    bool visible(int item) const;
    bool changed(int item) const;
    unsigned changes() const;  // counts items becoming changed
    std::string image(int item) const;  // lower-case name of its picture
    int scriptErrors() const;
    // Value of a script variable or expression, for tests.
    double evaluate(const char* expression);

private:
    struct Script;
    void award(const Event& e);
    void searchHoles(const std::vector<Event>& events);
    // In practice mode, the sounds of the table's parts.
    void effect(std::initializer_list<const char*> names, float x, float volume = 0.6f);
    void eventEffect(const Event& e);
    void keyEffect(Key key, bool down);
    void rollEffects(size_t sounded);
    size_t scriptSounds() const;
    bool scriptSounded(size_t since) const;
    void send(Key key, bool down);

    const Table& table_;
    BackglassState backglass_;
    bool glf_ = false;
    int sinceStatus_ = 0;
    std::string status_, played_;  // score line of a GLF table, now and last in play
    // With no script, lamps are lit by us: see lit().
    int clock_ = 0;                  // ms
    int time_ = 0;                   // ms since the start, with or without a script
    std::map<int, int> struck_;      // bumpers, and when they were last hit
    std::vector<int> flashUntil_;    // per item
    struct Hole { int since = 0, kicks = 0; };
    std::map<int, Hole> caught_;     // by item, in practice mode
    bool coin_ = false;       // a coin is in and Start has not used it yet
    int startedAt_ = -1;      // script time of that Start, ms
    bool houseRules_ = true;
    std::string missing_;  // see missingRom()
    std::vector<SoundRequest> effects_;
    std::map<std::string, long> heard_;  // when each kind of effect last played
    long stepped_ = 0;                   // ms
    long launchSince_ = -1;              // stepped_ when the launch key went down
    unsigned take_ = 0;                  // picks among recordings of one thing
    std::set<std::string> rolling_;      // loops of rolling balls now sounding
    bool scriptRolls_ = false;           // the script sounds them itself
    int ball_ = 1;
    long score_ = 0;
    void persist();
    std::string saveFile_, saved_;  // saved_: what the file holds
    Save save_;
    bool newBest_ = false;
    std::unique_ptr<Physics> physics_;
    std::unique_ptr<Script> script_;
};
