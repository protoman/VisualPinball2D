// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// Plays the table's sounds and music. Stays silent if there is no audio device.
//
// Sound effects are mixed here, because scripts change their pitch while they
// play and SDL_mixer cannot. SDL_mixer still decodes them and plays the music.
//
// Unpacked, a table's sounds can be larger than all its pictures. A small machine
// keeps them at half the rate and only so much of them: the short ones from the
// start, the others unpacked in the background when asked for, and the least
// used dropped.
#pragma once
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <random>
#include <string>
#include <vector>
#include "game.hpp"
#include "table.hpp"

struct Mix_Chunk;
#include "lock.hpp"
#ifdef __PPU__
#include "ps3/thread.hpp"
#endif
#include <SDL_mixer.h>  // the name of its music type differs between versions
struct SDL_Thread;
struct SDL_semaphore;

class Audio {
public:
    Audio(const Table& table, bool tight);  // tight: at a quarter of the rate
    ~Audio();
    Audio(const Audio&) = delete;
    Audio& operator=(const Audio&) = delete;

    void play(const std::vector<SoundRequest>& requests);
    void stop();  // everything
    void pause(bool paused);
    // The player's own levels, 0 to 1, over whatever the table asks for.
    void setVolume(float effects, float music);
    bool musicEnded();  // true once, after a piece of music has played through

private:
    static constexpr size_t kVoices = 32;
    struct Sound {
        const Asset* file = nullptr;  // the table's, packed
        Mix_Chunk* chunk = nullptr;                  // unpacked, while kept
        float rate = 44100;  // as recorded; pitch is given in Hz of this
        uint64_t used = 0;   // when last asked for
        bool asked = false;  // being unpacked in the background
    };
    struct Voice {
        const Sound* sound = nullptr;  // null if free
        std::string name;
        double at = 0, step = 1;  // in frames of the decoded sound
        float wander = 1;         // its random share of the pitch
        int loops = 0;
        float left = 1, right = 1;
    };
    static void mix(void* audio, uint8_t* stream, int bytes);
    static int unpack(void* audio);
    void start(const SoundRequest& r, Sound& sound);
    void keep(Sound& sound, Mix_Chunk* chunk);
    void collect();  // what was unpacked, and the plays that waited for it
    void playMusic(const SoundRequest& r);

    bool open_ = false;
    std::map<std::string, Sound> sounds_;
    size_t budget_ = 0, held_ = 0;  // bytes of unpacked sound; no budget: all of it
    int halvings_ = 0;              // of the rate they are kept at
    uint64_t clock_ = 0;            // counts the askings, to find the least used
    std::vector<SoundRequest> waiting_;                 // for their sound
    std::deque<Sound*> wanted_;                         // for the thread
    std::vector<std::pair<Sound*, Mix_Chunk*>> ready_;  // from the thread
    Lock queue_;                                        // guards those two
    SDL_semaphore* work_ = nullptr;
#ifdef __PPU__
    ps3::Thread thread_;
#else
    SDL_Thread* thread_ = nullptr;
#endif
    bool leaving_ = false;
    std::vector<Voice> voices_{kVoices};
    Lock lock_;        // the voices are read on the audio thread
    std::mt19937 random_{std::random_device{}()};
    std::string directory_;
    Mix_Music* music_ = nullptr;
    float musicScale_ = 1;  // the script's MusicVolume
    float trackVolume_ = 1;
    float effectsLevel_ = 1, musicLevel_ = 1;
    bool paused_ = false;
    bool musicPlaying_ = false;
};
