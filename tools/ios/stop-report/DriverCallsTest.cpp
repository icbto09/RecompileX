#include "DriverCalls.hpp"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

namespace {

std::string output;
std::uint64_t clockNow = 0;
thread_local const char* threadName = "queue 0x0";

struct Host {
    struct Line {
        std::string text;
        void Text(const char* value) { text += value; }
        void Decimal(std::uint64_t value) { text += " " + std::to_string(value); }
        void Write() { output += text + "\n", text.clear(); }
    };
    static std::uint64_t Now() { return clockNow; }
    static std::uint64_t Thread() { return reinterpret_cast<std::uint64_t>(&threadName); }
    static void Name(char* name, std::size_t size) { std::snprintf(name, size, "%s", threadName); }
};

using Calls = stop_report::DriverCalls<Host>;
constexpr std::uint64_t Millisecond = 1000000;
int other = 0;

int Submit(void* queue, std::uint32_t count, const void*, void* fence) {
    clockNow += Millisecond;
    return queue == &other && count == 2 && fence == &clockNow ? 5 : -1;
}
int Present(void*, const void*) { return clockNow += 2 * Millisecond, 0; }
int Acquire(void*, void*, std::uint64_t limit, void*, void*, std::uint32_t* index) { return clockNow += 3 * Millisecond, *index = 7, limit == 9 ? 0 : -1; }
int WaitSemaphores(void*, const void*, std::uint64_t limit) { return clockNow += 10 * Millisecond, limit == 11 ? 2 : -1; }
int WaitFences(void*, std::uint32_t count, void* const*, std::uint32_t all, std::uint64_t) { return clockNow += 20 * Millisecond, count == 1 && all == 1 ? 0 : -1; }

void* DeviceLookup(void*, const char* name) {
    const std::string wanted = name;
    if (wanted == "vkQueueSubmit") return reinterpret_cast<void*>(Submit);
    if (wanted == "vkQueuePresentKHR") return reinterpret_cast<void*>(Present);
    if (wanted == "vkAcquireNextImageKHR") return reinterpret_cast<void*>(Acquire);
    if (wanted == "vkWaitSemaphoresKHR") return reinterpret_cast<void*>(WaitSemaphores);
    if (wanted == "vkWaitForFences") return reinterpret_cast<void*>(WaitFences);
    return wanted == "vkCmdDraw" ? static_cast<void*>(&other) : nullptr;
}

bool Expect(const char* what, bool passed) {
    std::printf("%s %s\n", passed ? "ok" : "failed", what);
    if (!passed) std::printf("%s", output.c_str());
    return passed;
}

}

int main() {
    bool passed = Expect("others unchanged", Calls::Wrap("vkCreateDevice", &other) == &other && Calls::Wrap("vkGetDeviceProcAddr", nullptr) == nullptr);
    const auto lookup = reinterpret_cast<void* (*)(void*, const char*)>(Calls::Wrap("vkGetDeviceProcAddr", reinterpret_cast<void*>(DeviceLookup)));
    passed = Expect("device functions unchanged", lookup(nullptr, "vkCmdDraw") == &other && lookup(nullptr, "vkMissing") == nullptr) && passed;
    const auto submit = reinterpret_cast<int (*)(void*, std::uint32_t, const void*, void*)>(lookup(nullptr, "vkQueueSubmit"));
    const auto present = reinterpret_cast<int (*)(void*, const void*)>(lookup(nullptr, "vkQueuePresentKHR"));
    const auto acquire = reinterpret_cast<int (*)(void*, void*, std::uint64_t, void*, void*, std::uint32_t*)>(lookup(nullptr, "vkAcquireNextImageKHR"));
    const auto wait = reinterpret_cast<int (*)(void*, const void*, std::uint64_t)>(lookup(nullptr, "vkWaitSemaphoresKHR"));
    const auto fences = reinterpret_cast<int (*)(void*, std::uint32_t, void* const*, std::uint32_t, std::uint64_t)>(lookup(nullptr, "vkWaitForFences"));
    std::uint32_t index = 0;
    bool same = true;
    for (int frame = 0; frame < 4; ++frame) {
        same = submit(&other, 2, nullptr, &clockNow) == 5 && submit(&other, 2, nullptr, &clockNow) == 5 && same;
        same = wait(nullptr, nullptr, 11) == 2 && acquire(nullptr, nullptr, 9, nullptr, nullptr, &index) == 0 && index == 7 && present(nullptr, nullptr) == 0 && same;
    }
    std::thread([&] { threadName = "presenter", same = fences(nullptr, 1, nullptr, 1, 0) == 0 && same; }).join();
    passed = Expect("results passed on", same) && passed;
    Calls::Report(400 * Millisecond);
    passed = Expect("report", output == " frames 4 over ms 400 each ms 100 sent to the GPU 8 taking ms 8 shown taking ms 8 next picture taking ms 12\n"
        "   thread \"queue 0x0\" waited for the GPU times 4 taking ms 40\n   thread \"presenter\" waited for the GPU times 1 taking ms 20\n") && passed;
    output.clear();
    Calls::Report(400 * Millisecond);
    passed = Expect("counts start again", output == " frames 0 over ms 400 sent to the GPU 0 taking ms 0 shown taking ms 0 next picture taking ms 0\n") && passed;
    std::puts(passed ? "ok driver calls" : "failed driver calls");
    return passed ? 0 : 1;
}
