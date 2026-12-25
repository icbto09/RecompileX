#include "EmptyMemory.hpp"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {

std::string output;
std::vector<stop_report::MemoryRegion> regions;
std::map<std::uint64_t, std::size_t> usedPages;
std::uint64_t absentBegin = 0;
std::uint64_t absentEnd = 0;
std::uint64_t closedPage = 0;
std::uint64_t clockNow = 0;
constexpr std::uint64_t Page = 16384;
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
    static bool Region(std::uint64_t address, stop_report::MemoryRegion& region) {
        for (const auto& each : regions) {
            if (each.begin + each.bytes <= address) continue;
            region = each;
            return true;
        }
        return false;
    }
    static bool Present(std::uint64_t address, std::size_t pages, unsigned char* states) {
        for (std::size_t index = 0; index < pages; ++index) states[index] = address + index * Page < absentBegin || address + index * Page >= absentEnd;
        return true;
    }
    static bool Copy(std::uint64_t address, void* target, std::uint64_t bytes) {
        if (address == closedPage) return false;
        std::memset(target, 0, bytes);
        const auto used = usedPages.find(address);
        if (used != usedPages.end() && used->second < bytes) static_cast<unsigned char*>(target)[used->second] = 1;
        return true;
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
    constexpr std::uint64_t First = 0x40000000;
    constexpr std::uint64_t Second = 0x50000000;
    regions = {
        {First, 32 * Megabyte, 32 * Megabyte, 32 * Megabyte, 0, 0, 5},
        {0x48000000, 64 * Megabyte, 64 * Megabyte, 64 * Megabyte, 0, 2, 5},
        {0x4c000000, 64 * Megabyte, 64 * Megabyte, 64 * Megabyte, 0, 0, 1},
        {Second, 3 * Megabyte, 3 * Megabyte, 3 * Megabyte, 0, 0, 5},
        {Second + 3 * Megabyte, 5 * Megabyte, 5 * Megabyte, 5 * Megabyte, 0, 0, 5},
    };
    for (std::uint64_t at = First; at < First + 16 * Megabyte; at += 4 * Megabyte) usedPages[at] = Page - 1;
    for (std::uint64_t at = Second; at < Second + 4 * Megabyte; at += Page) usedPages[at] = 0;
    absentBegin = Second + 6 * Megabyte;
    absentEnd = Second + 8 * Megabyte;
    closedPage = Second + 4 * Megabyte;
    stop_report::EmptyMemory<Host>::Write();
    bool passed = Expect("empty blocks",
        " title memory mapped MB 40 present MB 38 unread MB 0 empty in blocks of KB 16 MB 33 empty in blocks of KB 64 MB 33 empty in blocks of KB 1024 MB 29 empty in blocks of KB 4096 MB 16 empty in blocks of KB 16384 MB 16 ms 3\n"
        " title memory region 0x40000000 size MB 32 empty MB 31\n"
        " title memory region 0x50300000 size MB 5 empty MB 1\n");
    regions.clear();
    stop_report::EmptyMemory<Host>::Write();
    passed = Expect("nothing mapped",
        " title memory mapped MB 0 present MB 0 unread MB 0 empty in blocks of KB 16 MB 0 empty in blocks of KB 64 MB 0 empty in blocks of KB 1024 MB 0 empty in blocks of KB 4096 MB 0 empty in blocks of KB 16384 MB 0 ms 3\n") && passed;
    return passed ? 0 : 1;
}
