#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_INDIRECTREADREPORT_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_INDIRECTREADREPORT_HPP

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics {

struct IndirectDimensionFacts {
    std::int32_t user = -1;
    std::int32_t folded = -1;
    bool shared = false;
    bool conflict = false;
    bool read = false;
};

struct IndirectReadFacts {
    const char* reason = "unknown";
    std::uint32_t opcode = 0;
    std::uint32_t records = 0;
    bool counted = false;
    bool mesh = false;
    std::int32_t drawIndex = -1;
    IndirectDimensionFacts vertex;
    IndirectDimensionFacts instance;
    const char* recordsRefused = nullptr;
};

class IndirectReadReport {
public:
    static constexpr std::size_t MaxPrograms = 256;
    static constexpr std::size_t ReportedPrograms = 8;

    void Describe(std::uint64_t program, const IndirectReadFacts& facts) {
        std::lock_guard lock(mutex);
        if (auto* entry = find(program); entry != nullptr) entry->facts = facts;
    }

    void RecordsRefused(std::uint64_t program, const char* why) {
        std::lock_guard lock(mutex);
        if (auto* entry = find(program); entry != nullptr) entry->facts.recordsRefused = why;
    }

    void Read(std::uint64_t program, double ms) {
        std::lock_guard lock(mutex);
        auto* entry = find(program);
        if (entry == nullptr) return;
        ++entry->reads;
        entry->ms += ms;
        entry->longestMs = std::max(entry->longestMs, ms);
    }

    std::string Take() {
        std::lock_guard lock(mutex);
        std::vector<std::pair<std::uint64_t, Entry>> read;
        for (auto& [program, entry] : programs) {
            if (entry.reads == 0) continue;
            read.emplace_back(program, entry);
            entry.reads = 0;
            entry.ms = 0;
            entry.longestMs = 0;
        }
        std::ranges::sort(read, [](const auto& left, const auto& right) { return left.second.ms != right.second.ms ? left.second.ms > right.second.ms : left.first < right.first; });
        std::string text;
        for (std::size_t i = 0; i < std::min(read.size(), ReportedPrograms); ++i) {
            const auto& [program, entry] = read[i];
            const auto& facts = entry.facts;
            char line[448];
            std::snprintf(line, sizeof(line), "%s0x%llx x%llu %.1f ms (longest %.1f) %s, %s, opcode 0x%x, %u records%s, draw index s%d, vertex %s, instance %s%s%s", i == 0 ? "" : "; ", static_cast<unsigned long long>(program), static_cast<unsigned long long>(entry.reads), entry.ms, entry.longestMs,
                    facts.reason, facts.mesh ? "mesh" : "vertex", facts.opcode, facts.records, facts.counted ? " counted" : "", facts.drawIndex, dimension(facts.vertex).c_str(), dimension(facts.instance).c_str(), facts.recordsRefused != nullptr ? ", records stay on the CPU: " : "", facts.recordsRefused != nullptr ? facts.recordsRefused : "");
            text += line;
        }
        if (read.size() > ReportedPrograms) text += "; " + std::to_string(read.size() - ReportedPrograms) + " more programs";
        return text;
    }

private:
    struct Entry {
        IndirectReadFacts facts;
        std::uint64_t reads = 0;
        double ms = 0;
        double longestMs = 0;
    };

    Entry* find(std::uint64_t program) {
        const auto known = programs.find(program);
        if (known != programs.end()) return &known->second;
        if (programs.size() >= MaxPrograms) return nullptr;
        return &programs[program];
    }

    static std::string dimension(const IndirectDimensionFacts& facts) {
        return "s" + std::to_string(facts.user) + "/s" + std::to_string(facts.folded) + (facts.shared ? " shared" : "") + (facts.conflict ? " conflict" : "") + (facts.read ? " read" : "");
    }

    std::mutex mutex;
    std::unordered_map<std::uint64_t, Entry> programs;
};

IndirectReadReport& IndirectReads();

}

#endif
