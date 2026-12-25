#include "TimeProfile.hpp"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {

std::string output;
std::uint64_t clockNow = 0;

struct Thread {
    const char* name;
    std::uint64_t share;
    std::vector<std::vector<std::uint64_t>> running;
    std::vector<std::vector<std::uint64_t>> waiting;
};

const std::map<unsigned int, Thread> threads{
    {1, {"game", 90, {{0x1010, 0x9000}, {0x1020, 0x9000}, {0x5000, 0x5100, 0x2345}}, {}}},
    {2, {"queue 0x0", 1, {{0x3000}}, {{0x5000, 0x5200, 0x4100, 0x4200, 0x5300, 0x4300, 0x4400}, {0x5000, 0x5200, 0x4104, 0x4200, 0x4300}, {0x5000, 0x5200}}}},
    {3, {"profile", 100, {{0x6000}}, {}}},
    {4, {"idle", 0, {}, {{0x5000}}}},
};
std::map<unsigned int, std::size_t> taken;

struct Host {
    struct Line {
        std::string text;
        void Text(const char* value) { text += value; }
        void Decimal(std::uint64_t value) { text += " " + std::to_string(value); }
        void Write() { output += text + "\n", text.clear(); }
    };
    static std::uint64_t Now() { return clockNow; }
    static void Sleep(unsigned int microseconds) { clockNow += microseconds * 1000ull; }
    static bool Own(unsigned int thread) { return thread == 3; }
    static bool Wanted(const char* name) { return std::strncmp(name, "queue 0", 7) == 0; }
    static int Threads(unsigned int* ports, int most) {
        int count = 0;
        for (const auto& [port, thread] : threads)
            if (count < most) ports[count++] = port;
        return count;
    }
    static bool Used(unsigned int port, stop_report::ThreadUse& use) {
        const auto& thread = threads.at(port);
        use.nanoseconds = clockNow * thread.share / 100;
        use.priority = static_cast<int>(port) + 40;
        std::strcpy(use.name, thread.name);
        return true;
    }
    static int Stack(unsigned int port, std::uint64_t* addresses, int most, bool& running) {
        const auto& thread = threads.at(port);
        const std::size_t turn = taken[port]++ % (thread.running.size() + thread.waiting.size());
        running = turn < thread.running.size();
        const auto& frames = running ? thread.running[turn] : thread.waiting[turn - thread.running.size()];
        int count = 0;
        for (const auto frame : frames)
            if (count < most) addresses[count++] = frame;
        return count;
    }
    static bool System(std::uint64_t address) { return address >= 0x5000 && address < 0x6000; }
    static std::uint64_t Symbol(std::uint64_t address) { return address & ~std::uint64_t{0xff}; }
    static void WriteCode(Line& line, std::uint64_t address) {
        char text[24];
        std::snprintf(text, sizeof(text), " %llx", static_cast<unsigned long long>(Symbol(address)));
        line.Text(text);
    }
};

bool Expect(const char* what, bool passed) {
    std::printf("%s %s\n", passed ? "ok" : "failed", what);
    if (!passed) std::printf("%s", output.c_str());
    return passed;
}

bool Has(const char* text) { return output.find(text) != std::string::npos; }

}

int main() {
    using Profile = stop_report::TimeProfile<Host>;
    clockNow = 1000000000;
    Profile::Sample(3000000000);
    bool passed = Expect("totals", Has(" time over ms 3000 threads 4 cores used percent 191 places not kept 0\n"));
    passed = Expect("busy thread", Has(" time of thread \"game\" percent of a core 90 running percent 100 of samples 280 priority 41\n   runs percent 66 1000\n   runs percent 33 5000 2300\n")) && passed;
    passed = Expect("waiting thread", Has(" time of thread \"queue 0x0\" percent of a core 1 running percent 25 of samples 280 priority 42\n   runs percent 25 3000\n   waits percent 25 4100 4200 4300 4400\n   waits percent 25 4100 4200 4300\n   waits percent 25 5000\n")) && passed;
    passed = Expect("others left out", !Has("\"profile\"") && !Has("\"idle\"")) && passed;
    static Profile::Table table;
    table.Clear();
    for (std::uint64_t index = 0; index < 5000; ++index) {
        const std::uint64_t code[Profile::Levels] = {index * 128};
        table.Add(1, true, code);
    }
    const std::uint64_t first[Profile::Levels] = {};
    table.Add(1, true, first);
    std::uint64_t counted = 0;
    for (const auto& place : table.places) counted += place.count;
    passed = Expect("full table", table.used == 3584 && table.dropped == 1416 && counted == 3585) && passed;
    std::puts(passed ? "ok time profile" : "failed time profile");
    return passed ? 0 : 1;
}
