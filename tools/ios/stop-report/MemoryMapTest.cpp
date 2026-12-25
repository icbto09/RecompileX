#include "MemoryMap.hpp"
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace {

std::string output;
std::vector<stop_report::MemoryRegion> regions;
std::uint64_t clockNow = 0;
bool heapKnown = true;
constexpr std::uint64_t Megabyte = std::uint64_t{1} << 20;

struct Host {
    struct Line {
        std::string text;
        void Text(const char* part) { text += part; }
        void Decimal(std::uint64_t value) { text += " " + std::to_string(value); }
        void Hex(std::uint64_t value) {
            char part[24];
            std::snprintf(part, sizeof(part), " 0x%llx", static_cast<unsigned long long>(value));
            text += part;
        }
        void Write() {
            output += text + "\n";
            text.clear();
        }
    };
    static std::uint64_t Now() { return clockNow += 3000000; }
    static bool Heap(std::uint64_t& used, std::uint64_t& taken) {
        used = 300 * Megabyte;
        taken = 450 * Megabyte;
        return heapKnown;
    }
    static bool Region(std::uint64_t address, stop_report::MemoryRegion& region) {
        for (const auto& each : regions) {
            if (each.begin + each.bytes <= address) continue;
            region = each;
            return true;
        }
        return false;
    }
};

bool Expect(const char* name, const std::string& expected) {
    const bool passed = output == expected;
    std::printf("%s %s\n", passed ? "ok" : "failed", name);
    if (!passed) std::printf("expected:\n%sfound:\n%s", expected.c_str(), output.c_str());
    output.clear();
    return passed;
}

}

int main() {
    regions = {
        {0x100000, 64 * Megabyte, 40 * Megabyte, 30 * Megabyte, 10 * Megabyte, 2, 1},
        {0x10000000, 2 * Megabyte, 2 * Megabyte, 2 * Megabyte, 0, 60, 1},
        {0x20000000, 64 * Megabyte, 20 * Megabyte, 20 * Megabyte, 0, 2, 1},
        {0x40000000, 512 * Megabyte, 500 * Megabyte, 400 * Megabyte, 0, 0, 3},
        {0x80000000, 128 * Megabyte, 128 * Megabyte, 0, 0, 33, 1},
    };
    stop_report::MemoryMap<Host>::Write();
    bool passed = Expect("kinds and regions",
        " memory map regions 5 ms 3 heap used MB 300 heap taken MB 450\n"
        " memory of kind 0 shared 3 size MB 512 resident MB 500 written MB 400 compressed MB 0 regions 1\n"
        " memory of kind 2 shared 1 size MB 128 resident MB 60 written MB 50 compressed MB 10 regions 2\n"
        " memory region 0x40000000 kind 0 shared 3 size MB 512 resident MB 500 written MB 400 compressed MB 0\n"
        " memory region 0x100000 kind 2 shared 1 size MB 64 resident MB 40 written MB 30 compressed MB 10\n"
        " memory region 0x20000000 kind 2 shared 1 size MB 64 resident MB 20 written MB 20 compressed MB 0\n");
    regions.clear();
    for (std::uint64_t index = 0; index < 300; ++index) regions.push_back({(index + 1) << 30, 16 * Megabyte, 16 * Megabyte, (index < 280 ? 1 : 16) * Megabyte, 0, static_cast<std::uint32_t>(index % 280), 1});
    heapKnown = false;
    stop_report::MemoryMap<Host>::Write();
    const std::string first = output.substr(0, output.find('\n') + 1);
    std::size_t lines = 0;
    for (const char letter : output) lines += letter == '\n';
    const bool bounded = first == " memory map regions 300 ms 3\n" && lines == 1 + 20 + 12;
    std::printf("%s many kinds\n", bounded ? "ok" : "failed");
    output.clear();
    regions.clear();
    stop_report::MemoryMap<Host>::Write();
    passed = Expect("nothing mapped", " memory map regions 0 ms 3\n") && passed;
    return passed && bounded ? 0 : 1;
}
