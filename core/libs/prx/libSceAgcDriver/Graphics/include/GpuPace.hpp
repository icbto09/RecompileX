#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_GPUPACE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_GPUPACE_HPP

#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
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
    std::uint32_t parts = 1;
    bool divisible = true;
};

struct DispatchPart {
    std::array<std::uint32_t, 3> base{};
    std::array<std::uint32_t, 3> count{};
};

std::vector<DispatchPart> SplitDispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z, std::uint32_t parts);

class GpuPace {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::uint32_t FastBatches = 8;
    static constexpr std::uint32_t FastShare = 8;
    static constexpr std::uint32_t MeasuredShare = 4;
    static constexpr std::size_t ReportedPrograms = 5;
    static constexpr std::uint32_t MostRepeats = 3;
    static constexpr std::array<std::uint32_t, 5> PartCounts{1, 8, 32, 16, 4};

    explicit GpuPace(std::chrono::milliseconds slowBatch) : slowBatch(slowBatch) {}

    static std::chrono::milliseconds SlowBatch();
    static void OverrideSlowBatchForTest(std::optional<std::chrono::milliseconds> slowBatch);

    void Submitted(std::uint64_t serial, std::vector<GpuWork> work, std::uint32_t draws, Clock::time_point at);
    void Completed(std::uint64_t serial, Clock::time_point at);
    bool Alone(const GpuWork& work) const;
    std::uint32_t Parts(const GpuWork& work) const;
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

    struct Tuning {
        std::array<double, PartCounts.size()> milliseconds{};
        std::size_t next = 1;
        std::size_t best = 0;
        bool wholeAgain = false;
        std::uint32_t repeats = 0;
        bool Done() const { return next == PartCounts.size() && !wholeAgain; }
        std::size_t Current() const { return next == PartCounts.size() ? (wholeAgain ? 0u : best) : next; }
    };

    static std::array<std::uint64_t, 4> tuningKey(const GpuWork& work) { return {work.program, work.x, work.y, work.z}; }
    void tune(const GpuWork& work, Clock::duration duration);
    void settle(std::deque<Entry>::const_iterator begin, std::deque<Entry>::const_iterator end, Clock::duration duration, Clock::time_point at);

    const std::chrono::milliseconds slowBatch;
    mutable AgcDriver::Mutex mutex;
    std::deque<Entry> entries;
    std::unordered_map<std::uint64_t, Program> programs;
    std::unordered_set<std::uint64_t> reports;
    std::map<std::array<std::uint64_t, 4>, Tuning> tunings;
    std::atomic<std::size_t> alone{0};
    std::atomic<bool> lost{false};
    Clock::time_point completedAt{};
};

}

#endif
