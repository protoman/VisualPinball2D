// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
#include "rom.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <map>
#include <mutex>
#include <thread>

#ifdef VXPINBALL_PINMAME
#include <libpinmame.h>
#ifdef __PPU__
#include "threads.hpp"  // this toolchain has no std::mutex
#endif
#endif

namespace rom {
#ifdef VXPINBALL_PINMAME
namespace {

std::string romFolder, stateFolder;
bool started = false;
Steadier steadier;

// The emulator calls from its own thread.
#ifdef __PPU__
using Mutex = ps3pm::mutex;
using Signal = ps3pm::condition_variable;
#else
using Mutex = std::mutex;
using Signal = std::condition_variable;
#endif
Mutex lock;
Signal stateChanged;
bool emulating = false;
std::vector<uint8_t> dots;
int dotsWide = 0, dotsHigh = 0, shades = 3, channels = 1;
unsigned frames = 0;
// Displays of seven-segment digits, by their number. PinMAME draws a picture of
// these itself for some machines only, so for the rest we do.
struct Digits {
    int top = 0, left = 0;
    std::vector<uint16_t> segments;  // bit 0 is segment a, ... 6 is g, 7 the comma
};
std::map<int, Digits> digits;
bool digitsChanged = false;
std::deque<int16_t> sound;  // stereo pairs
constexpr size_t kMostSound = kRate / 5 * 2;  // the rest is dropped, to stay in step

void PINMAMECALLBACK onLog(PINMAME_LOG_LEVEL level, const char* format, va_list args, void* const) {
    if (level != PINMAME_LOG_LEVEL_ERROR) return;
    std::vfprintf(stderr, format, args);
    std::fputc('\n', stderr);
}

void PINMAMECALLBACK onState(int state, void* const) {
    const std::lock_guard<Mutex> hold(lock);
    emulating = state == 1;  // 2 is still starting
    stateChanged.notify_all();
}

// Two displays of one length to a line, in the order they sit on the backbox.
void drawDigits() {
    constexpr int kWide = 128, kHigh = 32, kPitch = 7, kLine = 11, kGap = 6;
    std::vector<const Digits*> order;
    for (const auto& entry : digits) order.push_back(&entry.second);
    std::stable_sort(order.begin(), order.end(), [](const Digits* a, const Digits* b) {
        return a->top != b->top ? a->top < b->top : a->left < b->left;
    });
    std::vector<std::vector<const Digits*>> lines;
    // The big ones first: scores, then credits and ball.
    std::stable_sort(order.begin(), order.end(), [](const Digits* a, const Digits* b) {
        return a->segments.size() > b->segments.size();
    });
    for (const Digits* d : order) {
        if (lines.empty() || lines.back().size() > 1 || lines.back()[0]->segments.size() != d->segments.size())
            lines.emplace_back();
        lines.back().push_back(d);
    }
    dotsWide = kWide;
    dotsHigh = std::max(kHigh, int(lines.size()) * kLine);
    shades = 1;
    dots.assign(size_t(dotsWide) * size_t(dotsHigh), 0);
    // x, y, width and height of segments a to g in a digit of 5 by 9
    static constexpr int kBars[7][4] = {{1, 0, 3, 1}, {4, 1, 1, 3}, {4, 5, 1, 3}, {1, 8, 3, 1},
                                        {0, 5, 1, 3}, {0, 1, 1, 3}, {1, 4, 3, 1}};
    for (size_t row = 0; row < lines.size(); ++row) {
        int wide = -kGap;
        for (const Digits* d : lines[row]) wide += int(d->segments.size()) * kPitch + kGap;
        int x = std::max(0, (kWide - wide) / 2);
        const int y = int(row) * kLine + 1;
        for (const Digits* d : lines[row]) {
            for (uint16_t lit : d->segments) {
                if (x + kPitch <= kWide) {
                    for (int s = 0; s < 7; ++s)
                        if (lit & (1 << s))
                            for (int j = 0; j < kBars[s][3]; ++j)
                                for (int i = 0; i < kBars[s][2]; ++i)
                                    dots[size_t((y + kBars[s][1] + j) * kWide + x + kBars[s][0] + i)] = 1;
                    if (lit & 0x80) dots[size_t((y + 9) * kWide + x + 5)] = 1;
                }
                x += kPitch;
            }
            x += kGap;
        }
    }
}

void PINMAMECALLBACK onDisplay(int index, void* data, PinmameDisplayLayout* layout, void* const) {
    if (!data) return;
    const int type = layout->type & PINMAME_DISPLAY_TYPE_SEGMASK;
    const std::lock_guard<Mutex> hold(lock);
    if (type >= PINMAME_DISPLAY_TYPE_SEG10 && type <= PINMAME_DISPLAY_TYPE_SEG7SC) {
        Digits& d = digits[index];
        d.top = layout->top;
        d.left = layout->left;
        const auto* words = static_cast<const uint16_t*>(data);
        d.segments.assign(words, words + std::max(0, layout->length));
        digitsChanged = true;
        return;
    }
    if (type != PINMAME_DISPLAY_TYPE_DMD) return;
    digits.clear();  // PinMAME's own picture will do
    digitsChanged = false;
    dotsWide = layout->width;
    dotsHigh = layout->height;
    shades = std::max(1, (1 << layout->depth) - 1);
    const auto* bytes = static_cast<const uint8_t*>(data);
    dots.assign(bytes, bytes + size_t(dotsWide) * size_t(dotsHigh));
    ++frames;
}

int PINMAMECALLBACK onAudioAvailable(PinmameAudioInfo* info, void* const) {
    const std::lock_guard<Mutex> hold(lock);
    channels = info->channels;
    return info->samplesPerFrame;
}

int PINMAMECALLBACK onAudio(void* buffer, int samples, void* const) {
    const std::lock_guard<Mutex> hold(lock);
    const auto* in = static_cast<const int16_t*>(buffer);
    for (int i = 0; i < samples; ++i) {
        sound.push_back(in[i * channels]);
        sound.push_back(in[i * channels + (channels > 1 ? 1 : 0)]);
    }
    while (sound.size() > kMostSound) sound.pop_front();
    return samples;
}

template <class State, class Get>
Changes changes(int most, Get get) {
    Changes result;
    if (!started || most <= 0) return result;
    std::vector<State> states(static_cast<size_t>(most));
    const int count = get(states.data());
    for (int i = 0; i < count; ++i) result.push_back(states[size_t(i)]);
    return result;
}

}  // namespace

void configure(const std::string& roms, const std::string& state) {
    romFolder = roms;
    stateFolder = state;
}

bool available(const std::string& game) {
    // Plain names only: this comes from the table's script.
    if (romFolder.empty() || game.empty() || game.find_first_of("/\\.") != std::string::npos) return false;
    std::error_code error;
    return std::filesystem::exists(std::filesystem::path(romFolder) / (game + ".zip"), error);
}

namespace {
bool run(const std::string& game) {
    static PinmameConfig config = {PINMAME_AUDIO_FORMAT_INT16, kRate, "", &onState, nullptr, &onDisplay,
                                   &onAudioAvailable, &onAudio, nullptr, nullptr, nullptr, nullptr, nullptr,
                                   &onLog, nullptr};
    std::snprintf(const_cast<char*>(config.vpmPath), PINMAME_MAX_PATH, "%s/", stateFolder.c_str());
    PinmameSetConfig(&config);
    PinmameSetPath(PINMAME_FILE_TYPE_ROMS, romFolder.c_str());
    PinmameSetHandleKeyboard(0);
    PinmameSetHandleMechanics(0);
    PinmameSetDmdMode(PINMAME_DMD_MODE_RAW);
    {
        const std::lock_guard<Mutex> hold(lock);
        dots.clear();
        sound.clear();
        digits.clear();
        digitsChanged = false;
    }
    steadier.clear();
    started = PinmameRun(game.c_str()) == PINMAME_STATUS_OK;
    if (!started) return false;
    // The machine starts on a thread of its own, and would forget switches set
    // before it has: the table's balls in the trough, for one.
    std::unique_lock<Mutex> hold(lock);
    stateChanged.wait_for(hold, std::chrono::seconds(10), [] { return emulating; });
    started = emulating;
    return started;
}
}  // namespace

bool start(const std::string& game) {
    stop();
    if (!available(game)) return false;
    // A machine with a blank memory sets itself up and then ignores everything
    // until it is switched off and on again, so do that for it.
    const bool blank = !std::filesystem::exists(std::filesystem::path(stateFolder) / "nvram" / (game + ".nv"));
    if (!run(game)) return false;
    if (!blank) return true;
    std::this_thread::sleep_for(std::chrono::seconds(4));
    stop();
    return run(game);
}

void stop() {
    if (!started) return;
    started = false;
    PinmameStop();  // which writes the machine's memory
    const std::lock_guard<Mutex> hold(lock);
    dots.clear();
    sound.clear();
    digits.clear();
    digitsChanged = false;
}

bool running() { return started; }
void pause(bool on) { if (started) PinmamePause(on); }
void setSwitch(int number, int state) { if (started) PinmameSetSwitch(number, state); }
int getSwitch(int number) { return started ? PinmameGetSwitch(number) : 0; }
int solenoid(int number) { return started ? PinmameGetSolenoid(number) : 0; }
int lamp(int number) { return started ? PinmameGetLamp(number) : 0; }
int mech(int number) { return started ? PinmameGetMech(number) : 0; }
int gi(int number) { return started ? PinmameGetGI(number) : 0; }
int dip(int bank) { return started ? PinmameGetDIP(bank) : 0; }
void setDip(int bank, int value) { if (started) PinmameSetDIP(bank, value); }
void setSolMask(int low, int mask) { PinmameSetSolenoidMask(low, uint32_t(mask)); }

Changes changedSolenoids() {
    std::vector<PinmameSolenoidState> s(started ? size_t(PinmameGetMaxSolenoids()) : 0);
    const int count = s.empty() ? 0 : PinmameGetChangedSolenoids(s.data());
    Changes result;
    for (int i = 0; i < count; ++i) result.emplace_back(s[size_t(i)].solNo, s[size_t(i)].state);
    if (!started) return result;
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return steadier.filter(result, long(std::chrono::duration_cast<std::chrono::milliseconds>(now).count()));
}
Changes changedLamps() {
    std::vector<PinmameLampState> s(started ? size_t(PinmameGetMaxLamps()) : 0);
    const int count = s.empty() ? 0 : PinmameGetChangedLamps(s.data());
    Changes result;
    for (int i = 0; i < count; ++i) result.emplace_back(s[size_t(i)].lampNo, s[size_t(i)].state);
    return result;
}
Changes changedStrings() {
    std::vector<PinmameGIState> s(started ? size_t(PinmameGetMaxGIs()) : 0);
    const int count = s.empty() ? 0 : PinmameGetChangedGIs(s.data());
    Changes result;
    for (int i = 0; i < count; ++i) result.emplace_back(s[size_t(i)].giNo, s[size_t(i)].state);
    return result;
}

bool display(std::vector<uint8_t>& out, int& width, int& height, unsigned& frame) {
    const std::lock_guard<Mutex> hold(lock);
    if (digitsChanged) {
        drawDigits();
        digitsChanged = false;
        ++frames;
    }
    if (dots.empty() || frame == frames) return false;
    frame = frames;
    width = dotsWide;
    height = dotsHigh;
    out.resize(dots.size());
    for (size_t i = 0; i < dots.size(); ++i) out[i] = uint8_t(std::min<int>(dots[i], shades) * 255 / shades);
    return true;
}

std::vector<uint16_t> segments() {
    const std::lock_guard<Mutex> hold(lock);
    std::vector<uint16_t> out;
    for (const auto& entry : digits) out.insert(out.end(), entry.second.segments.begin(), entry.second.segments.end());
    return out;
}

void mix(int16_t* stereo, int count, float volume) {
    const std::lock_guard<Mutex> hold(lock);
    for (int i = 0; i < count * 2 && !sound.empty(); ++i) {
        stereo[i] = int16_t(std::clamp(int(stereo[i]) + int(float(sound.front()) * volume), -32768, 32767));
        sound.pop_front();
    }
}

#else  // built without PinMAME
void configure(const std::string&, const std::string&) {}
bool available(const std::string&) { return false; }
bool start(const std::string&) { return false; }
void stop() {}
bool running() { return false; }
void pause(bool) {}
void setSwitch(int, int) {}
int getSwitch(int) { return 0; }
int solenoid(int) { return 0; }
int lamp(int) { return 0; }
int mech(int) { return 0; }
int gi(int) { return 0; }
int dip(int) { return 0; }
void setDip(int, int) {}
std::vector<uint16_t> segments() { return {}; }
void setSolMask(int, int) {}
Changes changedSolenoids() { return {}; }
Changes changedLamps() { return {}; }
Changes changedStrings() { return {}; }
bool display(std::vector<uint8_t>&, int&, int&, unsigned&) { return false; }
void mix(int16_t*, int, float) {}
#endif
}  // namespace rom
