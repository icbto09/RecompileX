#include "prx/libSceAgcDriver/Execution/include/PictureTimeline.hpp"
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using AgcDriver::PictureTimeline;
using Cause = PictureTimeline::Cause;
using Clock = PictureTimeline::Clock;
using namespace std::chrono_literals;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error("picture timeline: " + message);
}

bool Has(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

void LaysOnePictureOut() {
    PictureTimeline timeline(10s);
    const auto start = Clock::now() + 1h;
    PictureTimeline::Bind(PictureTimeline::Track::Packets);
    timeline.Add(Cause::QueuedWork, "before", 0, 0, start - 5ms, start);
    Require(timeline.Picture(1, start).empty(), "a report appeared before a picture was sampled");
    Require(timeline.Sampling(), "the first picture is not sampled");
    PictureTimeline::Program(0x1000);
    timeline.Wrote("dispatch", 0x5000, 0x6000);
    PictureTimeline::Program(0x2000);
    timeline.Add(Cause::QueuedWork, "arguments_queued", 0x5010, 0x14, start + 10ms, start + 30ms);
    timeline.Add(Cause::GpuResults, "indirect-args", 0x9000, 0x14, start + 30ms, start + 40ms);
    timeline.Add(Cause::Label, nullptr, 0, 0, start + 50ms, start + 60ms);
    timeline.Add(Cause::GpuResults, "wait", 0, 0, start + 55ms, start + 60ms);
    timeline.Add(Cause::Lock, "short", 0, 0, start + 61ms, start + 61ms + 20us);
    PictureTimeline::Bind(PictureTimeline::Track::Commits);
    PictureTimeline::Program(0);
    timeline.Add(Cause::NoWork, nullptr, 0, 0, start - 10ms, start + 10ms);
    timeline.Add(Cause::LongItem, "draw", 0, 0, start + 20ms, start + 22ms);
    const auto lines = timeline.Picture(2, start + 100ms);
    Require(!timeline.Sampling(), "sampling went on after the report");
    Require(lines.size() == 7, "expected a summary and six events, found " + std::to_string(lines.size()));
    Require(Has(lines[0], "before present 2: 100.0 ms"), lines[0]);
    Require(Has(lines[0], "packets worked 60.0 waited queued work 20.0 GPU results 15.0 label 10.0"), lines[0]);
    Require(Has(lines[0], "commits worked 90.0 waited no work 10.0"), lines[0]);
    Require(Has(lines[1], "-10.0 ms 20.0 ms commits: no work"), lines[1]);
    Require(Has(lines[2], "+10.0 ms 20.0 ms packets: queued work, arguments_queued program 0x2000 at 0x5010+0x14, written by dispatch program 0x1000 range 0x1000"), lines[2]);
    Require(Has(lines[3], "commits: long item, draw"), lines[3]);
    Require(Has(lines[4], "GPU results, indirect-args program 0x2000 at 0x9000+0x14, writer not in this picture's queue"), lines[4]);
    Require(timeline.Picture(3, start + 5s).empty() && !timeline.Sampling(), "a picture was sampled too early");
    Require(timeline.Picture(4, start + 11s).empty() && timeline.Sampling(), "the next picture was not sampled");
}

void KeepsTheLongest() {
    PictureTimeline timeline(1s);
    const auto start = Clock::now() + 1h;
    timeline.Picture(1, start);
    PictureTimeline::Bind(PictureTimeline::Track::Packets);
    for (int i = 0; i < 5000; ++i) timeline.Add(Cause::Lock, "x", 0, 0, start + i * 1ms, start + i * 1ms + (i == 77 ? 900us : 200us));
    const auto lines = timeline.Picture(2, start + 6s);
    Require(lines.size() == PictureTimeline::MostLines + 1, "the report is not bounded");
    Require(Has(lines[0], "904 events not kept"), lines[0]);
    bool longest = false;
    for (const auto& line : lines) longest |= Has(line, "+77.0 ms 0.9 ms");
    Require(longest, "the longest wait is missing");
}

}

int main() {
    try {
        LaysOnePictureOut();
        KeepsTheLongest();
        std::cout << "picture timeline tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
