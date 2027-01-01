// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// Minimal read-only reader for OLE Compound Files (the .vpx container).
#pragma once
#include <cstdint>
#include <fstream>
#include <map>
#include <mutex>
#ifdef __PPU__
#include <atomic>
#include <unistd.h>
#endif
#include <string>
#include <vector>

#ifdef __PPU__
// The PS3's C++ library has no std::mutex.
class ReadLock {
public:
    void lock() {
        while (held_.test_and_set(std::memory_order_acquire)) usleep(500);
    }
    void unlock() { held_.clear(std::memory_order_release); }

private:
    std::atomic_flag held_ = ATOMIC_FLAG_INIT;
};
#else
using ReadLock = std::mutex;
#endif

class CompoundFile {
public:
    // Throws std::runtime_error if the file is unreadable or malformed.
    explicit CompoundFile(const std::string& path);
    bool has(const std::string& name) const { return streams_.count(name) != 0; }
    // Stream by path, e.g. "GameStg/GameData".
    std::vector<uint8_t> read(const std::string& name) const;

private:
    struct Entry { uint32_t start; uint64_t size; };
    std::vector<uint8_t> chain(uint32_t start, uint64_t size, bool mini) const;

    // Adds up to one sector run's worth of the file to out.
    void load(uint64_t at, size_t bytes, std::vector<uint8_t>& out) const;

    // Sectors are read as they are asked for: tables run to hundreds of MB.
    mutable std::ifstream in_;
    mutable ReadLock lock_;  // assets are read from more than one thread
    uint64_t length_ = 0;
    std::vector<uint8_t> miniStream_;
    std::vector<uint32_t> fat_, miniFat_;
    std::map<std::string, Entry> streams_;
    size_t sectorSize_ = 512, miniSectorSize_ = 64;
    uint32_t miniCutoff_ = 4096;
};
