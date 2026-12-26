#include "prx/libSceAgcDriver/Graphics/include/GpuPace.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

using namespace AgcDriver::Graphics;

namespace {

int failures = 0;

void Expect(bool condition, const std::string& what) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    ++failures;
}

class Gpu {
public:
    explicit Gpu(std::chrono::milliseconds slow) : pace(slow) {}

    std::uint32_t Parts(std::uint64_t program, std::uint32_t groups = 576) const { return pace.Parts({program, groups, 1, 1}); }

    void RunOne(std::uint64_t program, std::uint32_t groups, long long milliseconds) {
        pace.Submitted(++serial, {{program, groups, 1, 1, false, 100, Parts(program, groups)}}, 0, now);
        now += std::chrono::milliseconds(milliseconds);
        pace.Completed(serial, now);
    }

    void Run(std::vector<std::uint64_t> programs, long long milliseconds, std::uint32_t draws = 0) {
        std::vector<GpuWork> work;
        for (const auto program : programs) work.push_back({program, 1, 2, 3, false, 100});
        pace.Submitted(++serial, std::move(work), draws, now);
        now += std::chrono::milliseconds(milliseconds);
        pace.Completed(serial, now);
    }

    GpuPace pace;
    GpuPace::Clock::time_point now{std::chrono::hours(1)};
    std::uint64_t serial = 0;
};

constexpr std::chrono::milliseconds Slow{250};

void FastBatchesStayTogether() {
    Gpu gpu(Slow);
    for (int batch = 0; batch < 100; ++batch) gpu.Run({1, 2, 3}, 249);
    Expect(!gpu.pace.Alone({1}) && !gpu.pace.Alone({2}) && !gpu.pace.Alone({3}), "a batch under the limit set its programs apart");
}

void SlowProgramStaysAlone() {
    Gpu gpu(Slow);
    gpu.Run({1, 2, 3}, 900);
    Expect(gpu.pace.Alone({1}) && gpu.pace.Alone({2}) && gpu.pace.Alone({3}), "a slow batch did not set all of its programs apart");
    for (std::uint32_t batch = 0; batch < GpuPace::FastBatches; ++batch) {
        gpu.Run({1}, 2);
        gpu.Run({2}, 880);
        gpu.Run({3}, 40);
    }
    Expect(!gpu.pace.Alone({1}), "a program that is fast on its own stays apart");
    Expect(gpu.pace.Alone({2}), "the slow program went back into shared batches");
    Expect(gpu.pace.Alone({3}), "a program that takes a seventh of the limit went back into shared batches");
    Expect(!gpu.pace.Alone({4}), "a program that never ran is set apart");
}

void ProgramThatGrowsIsFound() {
    Gpu gpu(Slow);
    for (int batch = 0; batch < 20; ++batch) gpu.Run({1, 2}, 3);
    gpu.Run({1, 2}, 1125);
    Expect(gpu.pace.Alone({1}) && gpu.pace.Alone({2}), "a program that became slow was not set apart");
}

void WaitingBehindAnotherBatchIsNotCounted() {
    GpuPace pace(Slow);
    const GpuPace::Clock::time_point start{std::chrono::hours(1)};
    pace.Submitted(1, {{1, 1, 1, 1, false, 10}}, 0, start);
    pace.Submitted(2, {{2, 1, 1, 1, true, 10}}, 0, start);
    pace.Completed(1, start + std::chrono::milliseconds(1000));
    pace.Completed(2, start + std::chrono::milliseconds(1005));
    Expect(pace.Alone({1}), "the slow first batch was not found");
    Expect(!pace.Alone({2}), "a batch that waited for the slow one counted the wait as its own");
}

void BatchesThatFinishTogetherAreOne() {
    GpuPace pace(Slow);
    const GpuPace::Clock::time_point start{std::chrono::hours(1)};
    pace.Submitted(1, {{1, 1, 1, 1, false, 10}}, 0, start);
    pace.Submitted(2, {{2, 1, 1, 1, false, 10}}, 0, start);
    pace.Completed(2, start + std::chrono::milliseconds(600));
    Expect(pace.Alone({1}) && pace.Alone({2}), "two batches seen finished at once were not both suspected");
    pace.Completed(2, start + std::chrono::milliseconds(700));
    Expect(pace.Unfinished(start).empty(), "a finished batch is still listed as unfinished");
}

void ReportsNameTheRunningBatch() {
    GpuPace pace(Slow);
    const GpuPace::Clock::time_point start{std::chrono::hours(1)};
    pace.Submitted(7, {{0xabc, 4, 5, 6, false, 1234}}, 2, start);
    pace.Submitted(8, {{0xdef, 0, 0, 0, true, 99}}, 0, start);
    const auto text = pace.Unfinished(start + std::chrono::milliseconds(5000));
    Expect(text.find("running: batch 7, started 5000 ms ago, 2 draws and 1 dispatches (last 0xabc 4x5x6 in 1 parts, 1234 SPIR-V words)") == 0, "the running batch is described as: " + text);
    Expect(text.find("then batch 8") != std::string::npos && text.find("0xdef indirect") != std::string::npos, "the waiting batch is missing from: " + text);
}

void CodeIsReportedOnce() {
    Gpu gpu(Slow);
    gpu.Run({1, 2}, 900);
    Expect(!gpu.pace.TakeReport(1), "a program that was only suspected is reported");
    for (std::uint64_t program = 1; program <= 7; ++program) gpu.Run({program}, 900);
    gpu.Run({8}, 900, 3);
    Expect(!gpu.pace.TakeReport(8), "a batch with draws counted as the program alone");
    std::size_t reported = 0;
    for (std::uint64_t program = 1; program <= 7; ++program) reported += gpu.pace.TakeReport(program) ? 1u : 0u;
    Expect(reported == GpuPace::ReportedPrograms, std::to_string(reported) + " programs were reported");
    Expect(!gpu.pace.TakeReport(1), "a program was reported twice");
}

void PartsCoverTheDispatchOnce() {
    for (const auto& groups : std::vector<std::array<std::uint32_t, 3>>{{576, 1, 1}, {1, 1, 1}, {5, 3, 2}, {120, 68, 1}, {1, 1, 9}, {0, 0, 0}, {65535, 65535, 1}}) {
        for (const auto parts : GpuPace::PartCounts) {
            const auto split = SplitDispatch(groups[0], groups[1], groups[2], parts);
            const std::string what = std::to_string(groups[0]) + "x" + std::to_string(groups[1]) + "x" + std::to_string(groups[2]) + " in " + std::to_string(parts);
            std::uint64_t covered = 0;
            std::array<std::uint32_t, 3> next{};
            for (const auto& part : split) {
                bool adjacent = true;
                for (std::size_t axis = 0; axis < 3; ++axis) {
                    adjacent = adjacent && part.base[axis] == next[axis];
                    if (part.count[axis] != groups[axis]) next[axis] = part.base[axis] + part.count[axis];
                }
                Expect(adjacent, "a gap or an overlap between the parts of " + what);
                covered += static_cast<std::uint64_t>(part.count[0]) * part.count[1] * part.count[2];
            }
            Expect(covered == static_cast<std::uint64_t>(groups[0]) * groups[1] * groups[2], "the parts of " + what + " cover " + std::to_string(covered) + " groups");
            Expect(split.size() <= parts, "too many parts of " + what);
        }
    }
}

long long spinning(std::uint32_t parts) {
    switch (parts) {
    case 1: return 1200;
    case 4: return 300;
    case 8: return 90;
    case 16: return 40;
    default: return 60;
    }
}

void SlowDispatchKeepsItsFastestParts() {
    Gpu gpu(Slow);
    Expect(gpu.Parts(1) == 1, "an unknown program runs in parts");
    gpu.Run({1, 2}, 1200);
    for (int frame = 0; frame < 8; ++frame) gpu.RunOne(1, 576, spinning(gpu.Parts(1)));
    Expect(gpu.Parts(1) == 16, "the program settled on " + std::to_string(gpu.Parts(1)) + " parts");
    for (int frame = 0; frame < 40; ++frame) gpu.RunOne(1, 576, 5);
    Expect(!gpu.pace.Alone({1}), "a program that became fast in parts stays alone");
    Expect(gpu.Parts(1) == 16, "a program that became fast in parts forgot them");
}

void PartsThatDoNotHelpAreDropped() {
    Gpu gpu(Slow);
    gpu.Run({1, 2}, 900);
    for (int frame = 0; frame < 8; ++frame) gpu.RunOne(1, 576, gpu.Parts(1) == 1 ? 800 : 760);
    Expect(gpu.Parts(1) == 1, "parts that save five percent were kept");
    Expect(gpu.pace.Alone({1}), "the slow program shares batches again");
}

void SmallGainIsCheckedAgainstTheWholeAgain() {
    for (const bool firstRunWasSlow : {true, false}) {
        Gpu gpu(Slow);
        gpu.Run({1, 2}, 900);
        std::vector<std::uint32_t> tried;
        for (int frame = 0; frame < 6; ++frame) {
            const auto parts = gpu.Parts(1);
            tried.push_back(parts);
            const long long whole = frame == 0 || !firstRunWasSlow ? 800 : 480;
            gpu.RunOne(1, 576, parts == 1 ? whole : 500);
        }
        Expect(tried == std::vector<std::uint32_t>{1, 8, 32, 16, 4, 1}, "the whole dispatch was not timed a second time");
        Expect((gpu.Parts(1) == 1) == firstRunWasSlow, "the second time of the whole dispatch did not decide");
    }
}

void LargeGainSkipsTheWholeDispatch() {
    Gpu gpu(Slow);
    gpu.Run({1, 2}, 1200);
    int whole = 0;
    for (int frame = 0; frame < 12; ++frame) {
        whole += gpu.Parts(1) == 1 ? 1 : 0;
        gpu.RunOne(1, 576, spinning(gpu.Parts(1)));
    }
    Expect(whole == 1, "the slow whole dispatch ran " + std::to_string(whole) + " times while the parts were timed");
}

void HeavierWorkIsTimedAgain() {
    Gpu gpu(Slow);
    gpu.Run({1, 2}, 900);
    for (int frame = 0; frame < 8; ++frame) gpu.RunOne(1, 576, spinning(gpu.Parts(1)) / 3);
    Expect(gpu.Parts(1) == 16, "the first timing settled on " + std::to_string(gpu.Parts(1)));
    gpu.RunOne(1, 576, 400);
    std::vector<std::uint32_t> tried;
    for (int frame = 0; frame < 4; ++frame) {
        tried.push_back(gpu.Parts(1));
        gpu.RunOne(1, 576, gpu.Parts(1) == 32 ? 100 : 380);
    }
    Expect(tried == std::vector<std::uint32_t>{8, 32, 16, 4}, "the second timing did not try the parts again without the whole dispatch");
    Expect(gpu.Parts(1) == 32, "the second timing settled on " + std::to_string(gpu.Parts(1)));
}

void SizesOfOneProgramAreTimedApart() {
    Gpu gpu(Slow);
    gpu.Run({1, 2}, 900);
    for (int frame = 0; frame < 8; ++frame) {
        gpu.RunOne(1, 576, spinning(gpu.Parts(1)));
        gpu.RunOne(1, 128, gpu.Parts(1, 128) == 4 ? 70 : 200);
    }
    Expect(gpu.Parts(1) == 16, "the larger dispatch settled on " + std::to_string(gpu.Parts(1)));
    Expect(gpu.Parts(1, 128) == 4, "the smaller dispatch settled on " + std::to_string(gpu.Parts(1, 128)));
    Expect(gpu.Parts(1, 64) == 1, "a size that never ran is divided");
}

void ChangingWorkIsNotTimedForEver() {
    Gpu gpu(Slow);
    gpu.Run({1, 2}, 900);
    int changes = 0;
    auto last = gpu.Parts(1);
    for (int frame = 0; frame < 400; ++frame) {
        gpu.RunOne(1, 576, frame % 7 == 0 ? 600 : 70);
        const auto parts = gpu.Parts(1);
        changes += parts != last ? 1 : 0;
        last = parts;
    }
    Expect(changes <= 6 * (static_cast<int>(GpuPace::MostRepeats) + 1), "the parts of a dispatch with changing work changed " + std::to_string(changes) + " times");
}

void IndirectAndSmallDispatchesStayWhole() {
    GpuPace pace(Slow);
    GpuPace::Clock::time_point now{std::chrono::hours(1)};
    std::uint64_t serial = 0;
    const auto run = [&](GpuWork work) {
        pace.Submitted(++serial, {work}, 0, now);
        now += std::chrono::milliseconds(900);
        pace.Completed(serial, now);
    };
    for (int frame = 0; frame < 4; ++frame) {
        run({1, 0, 0, 0, true, 100});
        run({2, 4, 1, 1, false, 100});
        run({3, 576, 1, 1, false, 100, 1, false});
    }
    Expect(pace.Parts({1, 0, 0, 0, true}) == 1 && pace.Parts({2, 4, 1, 1}) == 1 && pace.Parts({3, 576, 1, 1, false, 100, 1, false}) == 1, "a dispatch that cannot be divided is timed in parts");
}

}

int main() {
    FastBatchesStayTogether();
    SlowProgramStaysAlone();
    ProgramThatGrowsIsFound();
    WaitingBehindAnotherBatchIsNotCounted();
    BatchesThatFinishTogetherAreOne();
    ReportsNameTheRunningBatch();
    CodeIsReportedOnce();
    PartsCoverTheDispatchOnce();
    SlowDispatchKeepsItsFastestParts();
    PartsThatDoNotHelpAreDropped();
    SmallGainIsCheckedAgainstTheWholeAgain();
    LargeGainSkipsTheWholeDispatch();
    HeavierWorkIsTimedAgain();
    SizesOfOneProgramAreTimedApart();
    ChangingWorkIsNotTimedForEver();
    IndirectAndSmallDispatchesStayWhole();
    if (failures != 0) {
        std::fprintf(stderr, "%d GPU pace checks failed\n", failures);
        return 1;
    }
    std::printf("GPU pace tests passed\n");
    return 0;
}
