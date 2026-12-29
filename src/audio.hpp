// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// Plays the table's sounds and music. Stays silent if there is no audio device.
//
// Sound effects are mixed here, because scripts change their pitch while they
// play and SDL_mixer cannot. SDL_mixer still decodes them and plays the music.
#pragma once
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <random>
#include <string>
#include <vector>
#include "game.hpp"
#include "table.hpp"

struct Mix_Chunk;
struct _Mix_Music;

class Audio {
public:
    explicit Audio(const Table& table);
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
        Mix_Chunk* chunk = nullptr;
        float rate = 44100;  // as recorded; pitch is given in Hz of this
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
    void playMusic(const SoundRequest& r);

    bool open_ = false;
    std::map<std::string, Sound> sounds_;
    std::vector<Voice> voices_{kVoices};
    std::mutex lock_;  // the voices are read on the audio thread
    std::mt19937 random_{std::random_device{}()};
    std::string directory_;
    _Mix_Music* music_ = nullptr;
    float musicScale_ = 1;  // the script's MusicVolume
    float trackVolume_ = 1;
    float effectsLevel_ = 1, musicLevel_ = 1;
    bool paused_ = false;
    bool musicPlaying_ = false;
};
