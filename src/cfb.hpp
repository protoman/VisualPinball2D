// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// Minimal read-only reader for OLE Compound Files (the .vpx container).
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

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

    std::vector<uint8_t> file_, miniStream_;
    std::vector<uint32_t> fat_, miniFat_;
    std::map<std::string, Entry> streams_;
    size_t sectorSize_ = 512, miniSectorSize_ = 64;
    uint32_t miniCutoff_ = 4096;
};
