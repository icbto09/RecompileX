#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_GPUPACE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_GPUPACE_HPP

#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace AgcDriver::Graphics {

struct GpuWork {
    std::uint64_t program = 0;
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t z = 0;
    bool indirect = false;
    std::size_t words = 0;
};

class GpuPace {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::uint32_t FastBatches = 8;
    static constexpr std::uint32_t FastShare = 8;
    static constexpr std::size_t ReportedPrograms = 3;

    explicit GpuPace(std::chrono::milliseconds slowBatch) : slowBatch(slowBatch) {}

    static std::chrono::milliseconds SlowBatch();
    static void OverrideSlowBatchForTest(std::optional<std::chrono::milliseconds> slowBatch);

    void Submitted(std::uint64_t serial, std::vector<GpuWork> work, std::uint32_t draws, Clock::time_point at);
    void Completed(std::uint64_t serial, Clock::time_point at);
    bool Alone(std::uint64_t program) const;
    bool TakeReport(std::uint64_t program);
    std::string Unfinished(Clock::time_point now) const;
    void ReportLost(Clock::time_point now);

private:
    struct Entry {
        std::uint64_t serial;
        std::vector<GpuWork> work;
        std::uint32_t draws;
        Clock::time_point submittedAt;
    };
    struct Program {
        std::uint32_t fast = 0;
        bool measured = false;
        Clock::time_point printed{};
    };

    void settle(std::deque<Entry>::const_iterator begin, std::deque<Entry>::const_iterator end, Clock::duration duration, Clock::time_point at);

    const std::chrono::milliseconds slowBatch;
    mutable AgcDriver::Mutex mutex;
    std::deque<Entry> entries;
    std::unordered_map<std::uint64_t, Program> programs;
    std::unordered_set<std::uint64_t> reports;
    std::atomic<std::size_t> alone{0};
    std::atomic<bool> lost{false};
    Clock::time_point completedAt{};
};

}

#endif
