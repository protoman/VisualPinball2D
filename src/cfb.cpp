// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// Layout follows Microsoft's published [MS-CFB] specification.
#include "cfb.hpp"
#include <algorithm>
#include <stdexcept>

namespace {
constexpr uint32_t kMaxSector = 0xFFFFFFFA;

uint32_t le(const std::vector<uint8_t>& d, size_t off, int bytes = 4) {
    if (off + bytes > d.size()) throw std::runtime_error("truncated compound file");
    uint32_t v = 0;
    for (int i = 0; i < bytes; ++i) v |= uint32_t(d[off + i]) << (8 * i);
    return v;
}
}

void CompoundFile::load(uint64_t at, size_t bytes, std::vector<uint8_t>& out) const {
    const size_t had = out.size();
    out.resize(had + bytes);
    in_.clear();
    in_.seekg(std::streamoff(at));
    if (!in_.read(reinterpret_cast<char*>(out.data() + had), std::streamsize(bytes)))
        throw std::runtime_error("truncated compound file");
}

CompoundFile::CompoundFile(const std::string& path) {
    in_.open(path, std::ios::binary);
    if (!in_) throw std::runtime_error("cannot open " + path);
    in_.seekg(0, std::ios::end);
    length_ = uint64_t(std::max<std::streamoff>(in_.tellg(), 0));

    std::vector<uint8_t> header;
    if (length_ >= 512) load(0, 512, header);
    if (header.empty() || le(header, 0) != 0xE011CFD0 || le(header, 4) != 0xE11AB1A1)
        throw std::runtime_error(path + " is not a .vpx file");
    const uint32_t shift = le(header, 30, 2);
    if (shift != 9 && shift != 12) throw std::runtime_error("unsupported sector size");
    sectorSize_ = size_t(1) << shift;
    miniCutoff_ = le(header, 56);

    auto sectorOffset = [&](uint32_t s) { return (size_t(s) + 1) * sectorSize_; };
    const size_t perSector = sectorSize_ / 4;

    // FAT sector list: 109 entries in the header, the rest in DIFAT sectors.
    std::vector<uint32_t> fatSectors;
    for (int i = 0; i < 109; ++i) {
        uint32_t s = le(header, 76 + 4 * i);
        if (s < kMaxSector) fatSectors.push_back(s);
    }
    // The FAT and its list are themselves in sectors.
    std::vector<uint8_t> sector;
    auto readSector = [&](uint32_t s) {
        sector.clear();
        load(sectorOffset(s), sectorSize_, sector);
    };
    uint32_t difat = le(header, 68);
    for (size_t guard = size_t(length_ / sectorSize_); difat < kMaxSector && guard; --guard) {
        readSector(difat);
        for (size_t i = 0; i + 1 < perSector; ++i) {
            uint32_t s = le(sector, 4 * i);
            if (s < kMaxSector) fatSectors.push_back(s);
        }
        difat = le(sector, 4 * (perSector - 1));
    }
    if (fatSectors.size() > length_ / sectorSize_) throw std::runtime_error("bad FAT");
    for (uint32_t s : fatSectors) {
        readSector(s);
        for (size_t i = 0; i < perSector; ++i) fat_.push_back(le(sector, 4 * i));
    }

    const std::vector<uint8_t> dir = chain(le(header, 48), UINT64_MAX, false);
    const size_t count = dir.size() / 128;
    if (!count) throw std::runtime_error("empty directory");

    const std::vector<uint8_t> mini = chain(le(header, 60), UINT64_MAX, false);
    for (size_t i = 0; i + 4 <= mini.size(); i += 4) miniFat_.push_back(le(mini, i));
    miniStream_ = chain(le(dir, 116), le(dir, 120), false);

    // Each storage holds its children as a binary tree of sibling ids, which can
    // be thousands deep in a large file, so it is walked without recursion.
    std::vector<bool> seen(count, false);
    std::vector<std::pair<uint32_t, std::string>> pending{{le(dir, 76), ""}};
    while (!pending.empty()) {
        const auto [id, prefix] = std::move(pending.back());
        pending.pop_back();
        if (id >= count || seen[id]) continue;
        seen[id] = true;
        const size_t at = size_t(id) * 128;
        const uint32_t nameBytes = std::min<uint32_t>(le(dir, at + 64, 2), 64);
        std::string name;
        for (uint32_t i = 0; i + 2 < nameBytes; i += 2) name += char(dir[at + i]);
        pending.emplace_back(le(dir, at + 68), prefix);
        pending.emplace_back(le(dir, at + 72), prefix);
        if (dir[at + 66] == 1)
            pending.emplace_back(le(dir, at + 76), prefix + name + "/");
        else if (dir[at + 66] == 2)
            streams_[prefix + name] = {le(dir, at + 116), le(dir, at + 120)};
    }
}

std::vector<uint8_t> CompoundFile::chain(uint32_t start, uint64_t size, bool mini) const {
    const auto& table = mini ? miniFat_ : fat_;
    const size_t unit = mini ? miniSectorSize_ : sectorSize_;
    const uint64_t length = mini ? miniStream_.size() : length_;
    std::vector<uint8_t> out;
    // Room at once for a size the file can hold, so as not to grow by doubling.
    if (size <= length) out.reserve(size_t(size) + unit);
    size_t guard = table.size();
    uint64_t runAt = 0;  // sectors that follow one another are read together
    size_t run = 0;
    for (uint32_t s = start; s < kMaxSector && out.size() + run < size; s = table[s]) {
        const uint64_t off = (uint64_t(s) + (mini ? 0 : 1)) * unit;
        if (s >= table.size() || off >= length || !guard--)
            throw std::runtime_error("corrupt sector chain");
        const size_t n = size_t(std::min<uint64_t>(unit, length - off));
        if (mini) {
            out.insert(out.end(), miniStream_.begin() + off, miniStream_.begin() + off + n);
        } else if (run && runAt + run == off && run < 1u << 18) {
            run += n;
        } else {
            if (run) load(runAt, run, out);
            runAt = off;
            run = n;
        }
    }
    if (run) load(runAt, run, out);
    if (out.size() > size) out.resize(size_t(size));
    return out;
}

std::vector<uint8_t> CompoundFile::read(const std::string& name) const {
    auto it = streams_.find(name);
    if (it == streams_.end()) throw std::runtime_error("missing stream " + name);
    const std::lock_guard<ReadLock> hold(lock_);
    return chain(it->second.start, it->second.size, it->second.size < miniCutoff_);
}
