#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <future>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using AgcDriver::DriverDetail::DrawPipeline;
using Range = DrawPipeline::Range;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error("draw pipeline writer drain: " + message);
}

void DrainWriters(const std::vector<Range>& ranges) {
    DrawPipeline::Queue0().DrainWriters(DrawPipeline::DrainReason::Indirect, ranges);
}

struct Gate {
    std::promise<void> promise;
    std::shared_future<void> opened = promise.get_future().share();
    bool open = false;

    void Open() {
        if (!std::exchange(open, true)) promise.set_value();
    }
    ~Gate() { Open(); }
};

void WaitsForTheWriterOnly() {
    auto& pipeline = DrawPipeline::Queue0();
    const bool wholeQueue = std::getenv("APS5_DRAIN_WHOLE_QUEUE") != nullptr;
    std::atomic<int> written{0};
    std::atomic<int> later{0};
    Gate held;
    Gate first;
    pipeline.Enqueue([&] { first.opened.wait(); ++written; }, {{0x1000, 0x2000}});
    pipeline.Enqueue([&] { ++written; }, {{0x1800, 0x2800}, {0x9000, 0xa000}});
    pipeline.Enqueue([&] { held.opened.wait(); ++later; }, {{0x4000, 0x5000}});
    pipeline.Enqueue([&] { ++later; }, {{0x6000, 0x7000}});
    std::thread opener([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        first.Open();
        if (!wholeQueue) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        held.Open();
    });
    DrainWriters({{0x1f00, 0x1f10}});
    opener.join();
    Require(written == 2, "the wait ended after " + std::to_string(written) + " of 2 writers of the range");
    Require(wholeQueue || (later == 0 && pipeline.Busy()), "the wait lasted until work behind the writers was committed");
    if (!wholeQueue) {
        DrainWriters({{0x8000, 0x8100}});
        Require(later == 0, "the wait for a range nobody writes lasted until other work was committed");
    }
    std::thread release([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        held.Open();
    });
    DrainWriters({{0x100, 0x200}, {0x6800, 0x6804}});
    release.join();
    Require(later == 2, "the wait for the last writer ended before it was committed");
    pipeline.Drain(DrawPipeline::DrainReason::Submission);
    Require(!pipeline.Busy(), "the queue is not empty after a whole drain");
}

void SeesEveryShortWriter() {
    std::atomic<bool> ran{false};
    for (int round = 0; round < 200; ++round) {
        ran = false;
        DrawPipeline::Queue0().Enqueue([&] { ran = true; }, {{0x1000, 0x2000}});
        DrawPipeline::Queue0().Enqueue([] {}, {{0x3000, 0x4000}});
        DrainWriters({{0x1000, 0x1004}});
        Require(ran, "a short wait returned before its writer ran");
    }
    DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Submission);
}

}

int main() {
    try {
        if (DrawPipeline::Depth() == 0) return 77;
        WaitsForTheWriterOnly();
        SeesEveryShortWriter();
        std::cout << "draw pipeline writer drain tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
