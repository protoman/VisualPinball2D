// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// What is remembered of one table between runs: the files and values its script
// saves, and the best scores of practice mode.
#pragma once
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <vector>

struct Save {
    static constexpr size_t kScores = 5;
    static constexpr size_t kLargest = 1 << 20;  // no record is longer
    std::map<std::string, std::string> files, values;
    std::vector<long> scores;  // best first

    // Whether the score is the best there has been.
    bool record(long score) {
        if (score <= 0) return false;
        const bool best = scores.empty() || score > scores.front();
        scores.insert(std::upper_bound(scores.begin(), scores.end(), score, std::greater<long>()), score);
        if (scores.size() > kScores) scores.resize(kScores);
        return best;
    }

    // Each record is a kind, the two lengths, then the bytes of each.
    std::string text() const {
        std::ostringstream out;
        const auto put = [&out](char kind, const std::string& name, const std::string& value) {
            out << kind << ' ' << name.size() << ' ' << value.size() << '\n' << name << value << '\n';
        };
        for (const auto& [name, value] : files) put('F', name, value);
        for (const auto& [name, value] : values) put('V', name, value);
        for (long score : scores) put('S', "", std::to_string(score));
        return out.str();
    }

    // A damaged or missing file gives what could be read.
    void parse(const std::string& text) {
        *this = {};
        std::istringstream in(text);
        char kind = 0;
        size_t first = 0, second = 0;
        while (in >> kind >> first >> second && in.get() == '\n') {
            if (first > kLargest || second > kLargest) break;
            std::string name(first, '\0'), value(second, '\0');
            if (!in.read(name.data(), std::streamsize(first)) || !in.read(value.data(), std::streamsize(second)))
                break;
            if (kind == 'F') files[name] = value;
            else if (kind == 'V') values[name] = value;
            else if (kind == 'S') record(std::atol(value.c_str()));
        }
    }

    void load(const std::string& path) {
        std::ifstream in(path, std::ios::binary);
        std::ostringstream all;
        if (in) all << in.rdbuf();
        parse(all.str());
    }

    // Written aside and then renamed, so that a crash leaves the old file whole.
    static bool store(const std::string& path, const std::string& text) {
        const std::string aside = path + ".new";
        std::ofstream out(aside, std::ios::binary);
        out << text;
        out.close();
        return out && std::rename(aside.c_str(), path.c_str()) == 0;
    }
};
