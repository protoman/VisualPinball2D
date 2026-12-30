// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// The machine's own program, run by PinMAME. Built without PinMAME, or with no
// ROM file for a table, nothing here does anything.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace rom {

using Changes = std::vector<std::pair<int, int>>;  // number and new state

// Outputs from 51 up are driven by boards of a machine's own, which PinMAME
// passes on unsmoothed: a coil held by pulses seems to switch off many times a
// second. Such an output is reported off only once it has stayed off a while.
class Steadier {
public:
    static constexpr int kFirst = 51;
    static constexpr long kHold = 250;  // milliseconds
    Changes filter(const Changes& raw, long now) {
        Changes out;
        for (const auto& [number, state] : raw) {
            if (number < kFirst) {
                out.emplace_back(number, state);
                continue;
            }
            Output& o = outputs_[number];
            if (state) {
                o.offSince = -1;
                if (!o.on) o.on = true, out.emplace_back(number, state);
            } else if (o.on) {
                o.offSince = now;
            }
        }
        for (auto& [number, o] : outputs_)
            if (o.on && o.offSince >= 0 && now - o.offSince >= kHold) o.on = false, out.emplace_back(number, 0);
        return out;
    }
    void clear() { outputs_.clear(); }

private:
    struct Output { bool on = false; long offSince = -1; };
    std::map<int, Output> outputs_;
};

// Where the ROM files are, and where the machine's memory (settings and high
// scores) is kept. Until this is called there are no ROMs.
void configure(const std::string& roms, const std::string& state);
bool available(const std::string& game);  // is there a ROM file for it

bool start(const std::string& game);
void stop();
bool running();
void pause(bool on);

void setSwitch(int number, int state);
int getSwitch(int number);
int solenoid(int number);
int lamp(int number);
int mech(int number);
int gi(int number);  // general illumination, strings from 0
int dip(int bank);
void setDip(int bank, int value);
void setSolMask(int low, int mask);
Changes changedSolenoids();
Changes changedLamps();
Changes changedStrings();  // general illumination

// The dot matrix display as brightness 0 to 255 per dot. False if there is
// none or it has not changed since frame.
bool display(std::vector<uint8_t>& dots, int& width, int& height, unsigned& frame);

// The lit segments of every digit, display after display, for a backglass. Bits
// a to g from the lowest, then the comma and two upright middle bars.
std::vector<uint16_t> segments();

// Adds the machine's sound to 16-bit stereo at the rate given to start with.
void mix(int16_t* stereo, int frames, float volume);
constexpr int kRate = 44100;

}  // namespace rom
