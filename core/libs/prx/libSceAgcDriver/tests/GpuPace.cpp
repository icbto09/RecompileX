#include "prx/libSceAgcDriver/Graphics/include/GpuPace.hpp"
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
    Expect(!gpu.pace.Alone(1) && !gpu.pace.Alone(2) && !gpu.pace.Alone(3), "a batch under the limit set its programs apart");
}

void SlowProgramStaysAlone() {
    Gpu gpu(Slow);
    gpu.Run({1, 2, 3}, 900);
    Expect(gpu.pace.Alone(1) && gpu.pace.Alone(2) && gpu.pace.Alone(3), "a slow batch did not set all of its programs apart");
    for (std::uint32_t batch = 0; batch < GpuPace::FastBatches; ++batch) {
        gpu.Run({1}, 2);
        gpu.Run({2}, 880);
        gpu.Run({3}, 40);
    }
    Expect(!gpu.pace.Alone(1), "a program that is fast on its own stays apart");
    Expect(gpu.pace.Alone(2), "the slow program went back into shared batches");
    Expect(gpu.pace.Alone(3), "a program that takes a seventh of the limit went back into shared batches");
    Expect(!gpu.pace.Alone(4), "a program that never ran is set apart");
}

void ProgramThatGrowsIsFound() {
    Gpu gpu(Slow);
    for (int batch = 0; batch < 20; ++batch) gpu.Run({1, 2}, 3);
    gpu.Run({1, 2}, 1125);
    Expect(gpu.pace.Alone(1) && gpu.pace.Alone(2), "a program that became slow was not set apart");
}

void WaitingBehindAnotherBatchIsNotCounted() {
    GpuPace pace(Slow);
    const GpuPace::Clock::time_point start{std::chrono::hours(1)};
    pace.Submitted(1, {{1, 1, 1, 1, false, 10}}, 0, start);
    pace.Submitted(2, {{2, 1, 1, 1, true, 10}}, 0, start);
    pace.Completed(1, start + std::chrono::milliseconds(1000));
    pace.Completed(2, start + std::chrono::milliseconds(1005));
    Expect(pace.Alone(1), "the slow first batch was not found");
    Expect(!pace.Alone(2), "a batch that waited for the slow one counted the wait as its own");
}

void BatchesThatFinishTogetherAreOne() {
    GpuPace pace(Slow);
    const GpuPace::Clock::time_point start{std::chrono::hours(1)};
    pace.Submitted(1, {{1, 1, 1, 1, false, 10}}, 0, start);
    pace.Submitted(2, {{2, 1, 1, 1, false, 10}}, 0, start);
    pace.Completed(2, start + std::chrono::milliseconds(600));
    Expect(pace.Alone(1) && pace.Alone(2), "two batches seen finished at once were not both suspected");
    pace.Completed(2, start + std::chrono::milliseconds(700));
    Expect(pace.Unfinished(start).empty(), "a finished batch is still listed as unfinished");
}

void ReportsNameTheRunningBatch() {
    GpuPace pace(Slow);
    const GpuPace::Clock::time_point start{std::chrono::hours(1)};
    pace.Submitted(7, {{0xabc, 4, 5, 6, false, 1234}}, 2, start);
    pace.Submitted(8, {{0xdef, 0, 0, 0, true, 99}}, 0, start);
    const auto text = pace.Unfinished(start + std::chrono::milliseconds(5000));
    Expect(text.find("running: batch 7, started 5000 ms ago, 2 draws and 1 dispatches (last 0xabc 4x5x6, 1234 SPIR-V words)") == 0, "the running batch is described as: " + text);
    Expect(text.find("then batch 8") != std::string::npos && text.find("0xdef indirect") != std::string::npos, "the waiting batch is missing from: " + text);
}

void CodeIsReportedOnce() {
    Gpu gpu(Slow);
    gpu.Run({1, 2}, 900);
    Expect(!gpu.pace.TakeReport(1), "a program that was only suspected is reported");
    for (std::uint64_t program = 1; program <= 5; ++program) gpu.Run({program}, 900);
    gpu.Run({6}, 900, 3);
    Expect(!gpu.pace.TakeReport(6), "a batch with draws counted as the program alone");
    std::size_t reported = 0;
    for (std::uint64_t program = 1; program <= 5; ++program) reported += gpu.pace.TakeReport(program) ? 1u : 0u;
    Expect(reported == GpuPace::ReportedPrograms, std::to_string(reported) + " programs were reported");
    Expect(!gpu.pace.TakeReport(1), "a program was reported twice");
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
    if (failures != 0) {
        std::fprintf(stderr, "%d GPU pace checks failed\n", failures);
        return 1;
    }
    std::printf("GPU pace tests passed\n");
    return 0;
}
