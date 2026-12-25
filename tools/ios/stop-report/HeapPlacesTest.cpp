#include "HeapPlaces.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

namespace {

std::string output;
thread_local std::vector<std::uint64_t> frames;
constexpr std::uint64_t Megabyte = std::uint64_t{1} << 20;

struct Host {
    struct Line {
        std::string text;
        void Text(const char* part) { text += part; }
        void Decimal(std::uint64_t value) { text += " " + std::to_string(value); }
        void Write() {
            output += text + "\n";
            text.clear();
        }
    };
    static int Stack(std::uint64_t* kept, int limit) {
        int count = 0;
        for (const auto frame : frames)
            if (count < limit) kept[count++] = frame;
        return count;
    }
    static bool System(std::uint64_t address) { return address < 0x1000; }
    static std::uint64_t Symbol(std::uint64_t address) { return address & ~std::uint64_t{0xff}; }
    static void WriteCode(Line& line, std::uint64_t address) {
        char part[24];
        std::snprintf(part, sizeof(part), " 0x%llx", static_cast<unsigned long long>(address));
        line.text += part;
    }
};

using Places = stop_report::HeapPlaces<Host>;

void Check(bool condition, const char* name) {
    if (!condition) {
        std::printf("failed %s\n%s", name, output.c_str());
        std::exit(1);
    }
    std::printf("ok %s\n", name);
}

void Take(std::uint64_t address, std::uint64_t bytes) { Places::Note(2 | 8, 1, bytes, 0, address, 0); }
void Give(std::uint64_t address) { Places::Note(4 | 8, 1, address, 0, 0, 0); }

std::uint64_t Shown(const char* name) {
    output.clear();
    Places::Write();
    const auto at = output.find(name);
    return at == std::string::npos ? 0 : std::strtoull(output.c_str() + at + std::string(name).size(), nullptr, 10);
}

}

int main() {
    frames = {0x10, 0x20, 0x2010, 0x3020, 0x30};
    for (std::uint64_t index = 0; index < 20; ++index) Take(0x100000000 + index * 16 * Megabyte, 2 * Megabyte);
    Check(Shown("heap places MB ") == 40 && output.find("heap place MB 40 samples 80 0x20 0x2010 0x3020\n") != std::string::npos, "large blocks");
    Places::Note(2 | 4 | 8, 1, 0x100000000, 6 * Megabyte, 0x300000000, 0);
    Check(Shown("heap places MB ") == 44, "a block that grows");
    Give(0x300000000);
    for (std::uint64_t index = 1; index < 20; ++index) Give(0x100000000 + index * 16 * Megabyte);
    Check(Shown("heap places MB ") == 0 && output.find("heap place MB") == std::string::npos, "blocks given back");
    Check(Places::Seen() == 21 && Places::Returned() == 21, "both sides counted");
    Places::Note(16, 1, 64 * Megabyte, 0, 0x100000000, 0);
    Check(Shown("heap places MB ") == 0, "other kinds");

    constexpr std::uint64_t Small = 1536;
    constexpr std::uint64_t Each = 80 * Megabyte / Small;
    const auto address = [](std::uint64_t thread, std::uint64_t index) { return 0x600000000 + (thread << 32) + index * Small; };
    std::vector<std::thread> threads;
    for (std::uint64_t thread = 0; thread < 4; ++thread) {
        threads.emplace_back([&, thread] {
            frames = {0x10, 0x5000 + thread * 0x1000 + 1, 0x9000};
            for (std::uint64_t index = 0; index < Each; ++index) Take(address(thread, index), Small);
            for (int again = 0; again < 20; ++again) {
                for (std::uint64_t index = again % 2; index < Each; index += 2) {
                    Give(address(thread, index));
                    Take(address(thread, index), Small);
                }
            }
        });
    }
    for (auto& thread : threads) thread.join();
    const auto total = Shown("heap places MB ");
    Check(total > 250 && total < 390 && output.find(" not kept 0\n") != std::string::npos, "an estimate from small blocks");
    const auto largest = Shown("heap place MB ");
    Check(largest > 55 && largest < 110, "a share for each place");
    threads.clear();
    for (std::uint64_t thread = 0; thread < 4; ++thread) {
        threads.emplace_back([&, thread] {
            for (std::uint64_t index = 0; index < Each; ++index) Give(address((thread + 1) % 4, index));
        });
    }
    for (auto& thread : threads) thread.join();
    Check(Shown("heap places MB ") == 0, "blocks given back by other threads");
    return 0;
}
