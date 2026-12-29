// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// The machine's own program, run by PinMAME. Built without PinMAME, or with no
// ROM file for a table, nothing here does anything.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace rom {

using Changes = std::vector<std::pair<int, int>>;  // number and new state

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
int dip(int bank);
void setDip(int bank, int value);
void setSolMask(int low, int mask);
Changes changedSolenoids();
Changes changedLamps();
Changes changedStrings();  // general illumination

// The dot matrix display as brightness 0 to 255 per dot. False if there is
// none or it has not changed since frame.
bool display(std::vector<uint8_t>& dots, int& width, int& height, unsigned& frame);

// Adds the machine's sound to 16-bit stereo at the rate given to start with.
void mix(int16_t* stereo, int frames, float volume);
constexpr int kRate = 44100;

}  // namespace rom
