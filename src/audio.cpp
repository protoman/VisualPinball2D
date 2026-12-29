// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
#include "audio.hpp"
#include "rom.hpp"
#include <SDL.h>
#include <SDL_mixer.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace {
namespace fs = std::filesystem;
constexpr int kRate = 44100;

// The rate a sound was recorded at, from its header.
float recordedRate(const std::vector<uint8_t>& d) {
    const auto at = [&](size_t i) {
        return uint32_t(d[i]) | uint32_t(d[i + 1]) << 8 | uint32_t(d[i + 2]) << 16 | uint32_t(d[i + 3]) << 24;
    };
    uint32_t rate = 0;
    if (d.size() > 28 && !std::memcmp(d.data(), "RIFF", 4) && !std::memcmp(d.data() + 12, "fmt ", 4)) rate = at(24);
    else if (d.size() > 44 && !std::memcmp(d.data(), "OggS", 4) && !std::memcmp(d.data() + 29, "vorbis", 6)) rate = at(40);
    return rate >= 4000 && rate <= 192000 ? float(rate) : float(kRate);
}

std::string lowered(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Finds a file below a folder the way Windows would, ignoring case. The name
// comes from a table's script, so it may not lead outside the folder.
fs::path findBelow(fs::path folder, std::string name) {
    std::replace(name.begin(), name.end(), '\\', '/');
    const fs::path wanted(name);
    if (wanted.empty() || wanted.is_absolute()) return {};
    for (const fs::path& part : wanted) {
        if (part == "..") return {};
        std::error_code error;
        fs::path found;
        for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
            if (lowered(it->path().filename().string()) == lowered(part.string())) found = it->path();
        if (found.empty()) return {};
        folder = found;
    }
    return folder;
}
}  // namespace

Audio::Audio(const Table& table) : directory_(table.directory) {
    // No changes of format allowed: the mixing below relies on it.
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0 ||
        Mix_OpenAudioDevice(kRate, AUDIO_S16SYS, 2, 1024, nullptr, 0) != 0) {
        std::fprintf(stderr, "no sound: %s\n", SDL_GetError());
        return;
    }
    open_ = true;
    Mix_Init(MIX_INIT_OGG | MIX_INIT_MP3);
    for (const auto& [name, data] : table.sounds) {
        SDL_RWops* source = SDL_RWFromConstMem(data.data(), int(data.size()));
        if (Mix_Chunk* chunk = source ? Mix_LoadWAV_RW(source, 1) : nullptr)
            sounds_[name] = {chunk, recordedRate(data)};
        else
            std::fprintf(stderr, "cannot read sound '%s': %s\n", name.c_str(), Mix_GetError());
    }
    Mix_SetPostMix(&Audio::mix, this);
}

Audio::~Audio() {
    if (!open_) return;
    Mix_SetPostMix(nullptr, nullptr);
    stop();
    for (auto& [name, sound] : sounds_) Mix_FreeChunk(sound.chunk);
    Mix_CloseAudio();
    Mix_Quit();
}

void Audio::stop() {
    if (!open_) return;
    {
        const std::lock_guard<std::mutex> hold(lock_);
        for (Voice& v : voices_) v.sound = nullptr;
    }
    Mix_HaltMusic();
    if (music_) Mix_FreeMusic(music_);
    music_ = nullptr;
    musicPlaying_ = false;
}

void Audio::pause(bool paused) {
    if (!open_) return;
    const std::lock_guard<std::mutex> hold(lock_);
    paused_ = paused;
    if (paused) Mix_PauseMusic();
    else Mix_ResumeMusic();
}

void Audio::setVolume(float effects, float music) {
    if (!open_) return;
    const std::lock_guard<std::mutex> hold(lock_);
    effectsLevel_ = effects;
    musicLevel_ = music;
    Mix_VolumeMusic(int(trackVolume_ * musicScale_ * musicLevel_ * MIX_MAX_VOLUME));
}

bool Audio::musicEnded() {
    if (!musicPlaying_ || Mix_PlayingMusic()) return false;
    musicPlaying_ = false;
    return true;
}

// Music comes from files beside the table, usually in a "music" folder.
void Audio::playMusic(const SoundRequest& r) {
    if (r.stop) {
        Mix_HaltMusic();
        musicPlaying_ = false;
        return;
    }
    if (r.name.empty()) {  // only the volume changed
        musicScale_ = r.volume;
        Mix_VolumeMusic(int(trackVolume_ * musicScale_ * musicLevel_ * MIX_MAX_VOLUME));
        return;
    }
    const fs::path folder = directory_.empty() ? fs::path(".") : fs::path(directory_);
    fs::path file = findBelow(findBelow(folder, "music"), r.name);
    if (file.empty()) file = findBelow(folder, r.name);
    Mix_HaltMusic();
    if (music_) Mix_FreeMusic(music_);
    music_ = file.empty() ? nullptr : Mix_LoadMUS(file.string().c_str());
    musicPlaying_ = music_ && Mix_PlayMusic(music_, 0) == 0;
    trackVolume_ = r.volume;
    if (musicPlaying_) Mix_VolumeMusic(int(trackVolume_ * musicScale_ * musicLevel_ * MIX_MAX_VOLUME));
    else std::fprintf(stderr, "cannot play music '%s'\n", r.name.c_str());
}

void Audio::play(const std::vector<SoundRequest>& requests) {
    if (!open_) return;
    for (const SoundRequest& r : requests) {
        if (r.music) {
            playMusic(r);
            continue;
        }
        const auto found = sounds_.find(r.name);
        if (found == sounds_.end()) continue;
        const Sound& sound = found->second;
        const std::lock_guard<std::mutex> hold(lock_);
        Voice* voice = nullptr;
        for (Voice& v : voices_)
            if (v.sound && v.name == r.name) {
                if (r.stop) v.sound = nullptr;
                else if (r.reuse) voice = &v;
            }
        if (r.stop) continue;
        const bool fresh = !voice;
        if (fresh)
            for (Voice& v : voices_)
                if (!v.sound) { voice = &v; break; }
        if (!voice) continue;  // all busy
        if (fresh || r.restart) {
            const float chance = std::uniform_real_distribution<float>(-1, 1)(random_);
            *voice = {&sound, r.name, 0, 1, 1 + chance * r.randomPitch, r.loops, 1, 1};
        }
        voice->step = std::clamp(double((sound.rate + r.pitch) / sound.rate * voice->wander), 0.1, 4.0);
        voice->left = r.volume * std::min(1.f, 1 - r.pan);
        voice->right = r.volume * std::min(1.f, 1 + r.pan);
    }
}

// Runs on the audio thread: adds the sound effects on top of the music.
void Audio::mix(void* audio, uint8_t* stream, int bytes) {
    Audio& self = *static_cast<Audio*>(audio);
    int16_t* out = reinterpret_cast<int16_t*>(stream);
    const int frames = bytes / 4;
    const std::lock_guard<std::mutex> hold(self.lock_);
    if (self.paused_) return;
    rom::mix(out, frames, self.effectsLevel_);  // the machine's own sound
    for (Voice& v : self.voices_) {
        if (!v.sound) continue;
        const int16_t* in = reinterpret_cast<const int16_t*>(v.sound->chunk->abuf);
        const size_t length = v.sound->chunk->alen / 4;
        if (!length) { v.sound = nullptr; continue; }
        for (int i = 0; i < frames; ++i) {
            while (v.at >= double(length)) {
                if (v.loops == 0) break;
                if (v.loops > 0) --v.loops;
                v.at -= double(length);
            }
            if (v.at >= double(length)) { v.sound = nullptr; break; }
            const size_t a = size_t(v.at), b = a + 1 < length ? a + 1 : (v.loops ? 0 : a);
            const float t = float(v.at - double(a));
            const float gain[2] = {v.left * self.effectsLevel_, v.right * self.effectsLevel_};
            for (int side = 0; side < 2; ++side) {
                const float sample = float(in[a * 2 + side]) * (1 - t) + float(in[b * 2 + side]) * t;
                const int sum = out[i * 2 + side] + int(sample * gain[side]);
                out[i * 2 + side] = int16_t(std::clamp(sum, -32768, 32767));
            }
            v.at += v.step;
        }
    }
}
