// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
#include "audio.hpp"
#include "log.hpp"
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
constexpr size_t kSmallBudget = 96u << 20;  // of unpacked sound, on a small machine
constexpr size_t kLong = 2u << 20;           // unpacked: music and speech, not effects
constexpr size_t kPackedEffect = 200u << 10;  // packed: larger is not unpacked until asked for

// What may be held of unpacked sound; 0 for no limit.
size_t budget() {
    if (const char* set = std::getenv("VXPINBALL_SOUND_MB")) return size_t(std::atol(set)) << 20;
    const long total = logfile::total();
    return total > 0 && total < 1536 ? kSmallBudget : 0;
}

// Halves the rate of an unpacked sound, and so its size: each pair of stereo
// frames becomes their average.
void halve(Mix_Chunk* chunk) {
    int16_t* sample = reinterpret_cast<int16_t*>(chunk->abuf);
    const size_t frames = chunk->alen / 8;
    for (size_t i = 0; i < frames; ++i)
        for (int side = 0; side < 2; ++side)
            sample[i * 2 + side] = int16_t((sample[i * 4 + side] + sample[i * 4 + 2 + side]) / 2);
    chunk->alen = Uint32(frames * 4);
    if (chunk->allocated && chunk->alen)
        if (void* smaller = SDL_realloc(chunk->abuf, chunk->alen)) chunk->abuf = static_cast<Uint8*>(smaller);
}

Mix_Chunk* decode(const std::vector<uint8_t>& data, int halvings) {
    SDL_RWops* source = SDL_RWFromConstMem(data.data(), int(data.size()));
    Mix_Chunk* chunk = source ? Mix_LoadWAV_RW(source, 1) : nullptr;
    for (int i = 0; chunk && i < halvings; ++i) halve(chunk);
    return chunk;
}

// The rate a sound was recorded at, from its header.
float recordedRate(const std::vector<uint8_t>& d) {
    const auto at = [&](size_t i) {
        return uint32_t(d[i]) | uint32_t(d[i + 1]) << 8 | uint32_t(d[i + 2]) << 16 | uint32_t(d[i + 3]) << 24;
    };
    uint32_t rate = 0;
    if (d.size() >= 28 && !std::memcmp(d.data(), "RIFF", 4) && !std::memcmp(d.data() + 12, "fmt ", 4)) rate = at(24);
    else if (d.size() >= 44 && !std::memcmp(d.data(), "OggS", 4) && !std::memcmp(d.data() + 29, "vorbis", 6)) rate = at(40);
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

Audio::Audio(const Table& table, bool tight) : directory_(table.directory) {
    // No changes of format allowed: the mixing below relies on it.
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0 ||
        Mix_OpenAudioDevice(kRate, AUDIO_S16SYS, 2, 1024, nullptr, 0) != 0) {
        std::fprintf(stderr, "no sound: %s\n", SDL_GetError());
        logfile::line("no sound (%s): %s", SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "no driver",
                      SDL_GetError());
        return;
    }
    logfile::line("sound through %s", SDL_GetCurrentAudioDriver());
    open_ = true;
    Mix_Init(MIX_INIT_OGG | MIX_INIT_MP3);
    budget_ = budget();
    if (tight && !budget_) budget_ = kSmallBudget;
    // Half the rate where memory is limited, a quarter where the table is large.
    halvings_ = tight ? 2 : budget_ ? 1 : 0;
    std::vector<std::pair<size_t, std::string>> bySize;
    for (const auto& [name, data] : table.sounds) {
        sounds_[name].file = &data;
        sounds_[name].rate = recordedRate(data.head());
        bySize.push_back({data.size(), name});
    }
    // With a budget, the shortest first, and only half of it: the rest is for
    // what turns out to be played.
    std::sort(bySize.begin(), bySize.end());
    for (const auto& [size, name] : bySize) {
        if (budget_ && (held_ >= budget_ / 2 || size > kPackedEffect)) break;
        Sound& sound = sounds_[name];
        Mix_Chunk* chunk = decode(sound.file->bytes(), halvings_);
        if (!chunk) std::fprintf(stderr, "cannot read sound '%s': %s\n", name.c_str(), Mix_GetError());
        else if (budget_ && held_ + chunk->alen > budget_ / 2) Mix_FreeChunk(chunk);  // left for later
        else keep(sound, chunk);
    }
    logfile::line("sounds: %u, %u MB unpacked%s", unsigned(sounds_.size()), unsigned(held_ >> 20), budget_ ? ", the rest as needed" : "");
    if (budget_) {
        work_ = SDL_CreateSemaphore(0);
#ifdef __PPU__
        if (work_) thread_.start([](void* self) { Audio::unpack(self); }, this, "sounds", 0x40000);
#else
        thread_ = work_ ? SDL_CreateThread(&Audio::unpack, "sounds", this) : nullptr;
#endif
    }
    Mix_SetPostMix(&Audio::mix, this);
}

Audio::~Audio() {
    if (!open_) return;
    Mix_SetPostMix(nullptr, nullptr);
    stop();
#ifdef __PPU__
    const bool unpacking = thread_.running();
#else
    const bool unpacking = thread_ != nullptr;
#endif
    if (unpacking) {
        {
            const std::lock_guard<Lock> hold(queue_);
            leaving_ = true;
        }
        SDL_SemPost(work_);
#ifdef __PPU__
        thread_.join();
#else
        SDL_WaitThread(thread_, nullptr);
#endif
    }
    if (work_) SDL_DestroySemaphore(work_);
    for (auto& [sound, chunk] : ready_)
        if (chunk) Mix_FreeChunk(chunk);
    for (auto& [name, sound] : sounds_)
        if (sound.chunk) Mix_FreeChunk(sound.chunk);
    Mix_CloseAudio();
    Mix_Quit();
}

void Audio::stop() {
    if (!open_) return;
    {
        const std::lock_guard<Lock> hold(lock_);
        for (Voice& v : voices_) v.sound = nullptr;
    }
    waiting_.clear();
    Mix_HaltMusic();
    if (music_) Mix_FreeMusic(music_);
    music_ = nullptr;
    musicPlaying_ = false;
}

void Audio::pause(bool paused) {
    if (!open_) return;
    {
        // Held only for the flag: SDL_mixer takes the audio lock, which the
        // mixing thread holds while it waits for this one.
        const std::lock_guard<Lock> hold(lock_);
        paused_ = paused;
    }
    if (paused) Mix_PauseMusic();
    else Mix_ResumeMusic();
}

void Audio::setVolume(float effects, float music) {
    if (!open_) return;
    {
        const std::lock_guard<Lock> hold(lock_);  // not held for SDL_mixer
        effectsLevel_ = effects;
        musicLevel_ = music;
    }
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

// The background thread: unpacks what is asked for.
int Audio::unpack(void* audio) {
    Audio& self = *static_cast<Audio*>(audio);
    for (;;) {
        SDL_SemWait(self.work_);
        Sound* sound = nullptr;
        {
            const std::lock_guard<Lock> hold(self.queue_);
            if (self.leaving_) return 0;
            if (self.wanted_.empty()) continue;
            sound = self.wanted_.front();
            self.wanted_.pop_front();
        }
        Mix_Chunk* chunk = decode(sound->file->bytes(), self.halvings_);
        const std::lock_guard<Lock> hold(self.queue_);
        self.ready_.push_back({sound, chunk});
    }
}

// Holds an unpacked sound, dropping the least used to stay within the budget.
void Audio::keep(Sound& sound, Mix_Chunk* chunk) {
    sound.chunk = chunk;
    sound.used = ++clock_;
    held_ += chunk->alen;
    std::vector<Mix_Chunk*> dropped;
    while (budget_ && held_ > budget_) {
        const std::lock_guard<Lock> hold(lock_);
        // Long ones go first. A long one coming in never pushes out effects:
        // those are wanted at once, so it may go over the budget by itself.
        Sound* oldest[2] = {nullptr, nullptr};  // short, long
        for (auto& [name, other] : sounds_) {
            if (!other.chunk || &other == &sound) continue;
            Sound*& best = oldest[other.chunk->alen > kLong];
            if (best && other.used >= best->used) continue;
            bool playing = false;
            for (const Voice& v : voices_) playing = playing || v.sound == &other;
            if (!playing) best = &other;
        }
        Sound* out = oldest[1] ? oldest[1] : chunk->alen > kLong ? nullptr : oldest[0];
        if (!out) break;
        held_ -= out->chunk->alen;
        dropped.push_back(out->chunk);
        out->chunk = nullptr;
    }
    // Only now: freeing takes SDL's audio lock, which the mixing thread holds
    // while it waits for ours.
    for (Mix_Chunk* old : dropped) Mix_FreeChunk(old);
}

void Audio::collect() {
    std::vector<std::pair<Sound*, Mix_Chunk*>> ready;
    {
        const std::lock_guard<Lock> hold(queue_);
        ready.swap(ready_);
    }
    for (auto& [sound, chunk] : ready) {
        sound->asked = false;
        if (chunk) keep(*sound, chunk);
        for (size_t i = 0; i < waiting_.size();) {
            const auto found = sounds_.find(waiting_[i].name);
            if (found == sounds_.end() || &found->second != sound) { ++i; continue; }
            if (chunk) start(waiting_[i], *sound);
            waiting_.erase(waiting_.begin() + std::ptrdiff_t(i));
        }
    }
}

void Audio::start(const SoundRequest& r, Sound& sound) {
    const std::lock_guard<Lock> hold(lock_);
    Voice* voice = nullptr;
    for (Voice& v : voices_)
        if (v.sound && v.name == r.name) {
            if (r.stop) v.sound = nullptr;
            else if (r.reuse) voice = &v;
        }
    if (r.stop) return;
    const bool fresh = !voice;
    if (fresh)
        for (Voice& v : voices_)
            if (!v.sound) { voice = &v; break; }
    if (!voice) return;  // all busy
    if (fresh || r.restart) {
        const float chance = std::uniform_real_distribution<float>(-1, 1)(random_);
        *voice = {&sound, r.name, 0, 1, 1 + chance * r.randomPitch, r.loops, 1, 1};
    }
    voice->step = std::clamp(double((sound.rate + r.pitch) / sound.rate * voice->wander), 0.1, 4.0);
    voice->step /= 1 << halvings_;  // fewer frames to go through
    voice->left = r.volume * std::min(1.f, 1 - r.pan);
    voice->right = r.volume * std::min(1.f, 1 + r.pan);
}

void Audio::play(const std::vector<SoundRequest>& requests) {
    if (!open_) return;
    collect();
    for (const SoundRequest& r : requests) {
        if (r.music) {
            playMusic(r);
            continue;
        }
        const auto found = sounds_.find(r.name);
        if (found == sounds_.end()) continue;
        Sound& sound = found->second;
        sound.used = ++clock_;
        if (r.stop)  // whatever still waits for it is not wanted any more
            waiting_.erase(std::remove_if(waiting_.begin(), waiting_.end(),
                                          [&](const SoundRequest& w) { return w.name == r.name; }),
                           waiting_.end());
        if (sound.chunk || r.stop) {
            start(r, sound);
#ifdef __PPU__
        } else if (thread_.running()) {
#else
        } else if (thread_) {
#endif
            waiting_.push_back(r);
            if (!sound.asked) {
                sound.asked = true;
                {
                    const std::lock_guard<Lock> hold(queue_);
                    wanted_.push_back(&sound);
                }
                SDL_SemPost(work_);
            }
        }
    }
}

// Runs on the audio thread: adds the sound effects on top of the music.
void Audio::mix(void* audio, uint8_t* stream, int bytes) {
    Audio& self = *static_cast<Audio*>(audio);
    int16_t* out = reinterpret_cast<int16_t*>(stream);
    const int frames = bytes / 4;
    const std::lock_guard<Lock> hold(self.lock_);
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
