#include "VideoPlayer.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {

using GuestFunction = void (*)(std::uint64_t*);

std::string output;
std::map<std::uint64_t, GuestFunction> table;
std::uint64_t received[70];
std::uint64_t receivedAddress = 0;
std::uint32_t frames = 0;

void NativeInit(std::uint64_t* context) {
    receivedAddress = context[7];
    std::memcpy(received, reinterpret_cast<const void*>(context[7]), sizeof(received));
    context[0] = 0;
}

void NativeAdd(std::uint64_t* context) { context[0] = context[6]; }
void NativeFrame(std::uint64_t* context) { context[0] = frames++ == 5 ? 1 : 0; }

void Register(std::uint64_t address, GuestFunction function) { table[address] = function; }
GuestFunction Lookup(std::uint64_t address) { return table.contains(address) ? table[address] : nullptr; }
GuestFunction FindGuest(std::uint64_t address) { return address >= 0x400000 && address < 0x500000 ? NativeAdd : nullptr; }
std::uint64_t CallbackFor(std::uint64_t address) { return address + 0x10000000; }

struct Host {
    struct Line {
        std::string text;
        void Text(const char* value) { text += value; }
        void Decimal(std::uint64_t value) { text += " " + std::to_string(value); }
        void Hex(std::uint64_t value) {
            char digits[32];
            std::snprintf(digits, sizeof(digits), " 0x%llx", static_cast<unsigned long long>(value));
            text += digits;
        }
        void Write() {
            output += text + "\n";
            text.clear();
        }
    };

    static void* Find(const char* name) {
        const std::map<std::string, void*> found{{"_ZN2rx12RegisterHostEyPFvPNS_12GuestContextEE", reinterpret_cast<void*>(Register)}, {"_ZN2rx10HostLookupEy", reinterpret_cast<void*>(Lookup)},
            {"_ZN2rx9FindGuestEy", reinterpret_cast<void*>(FindGuest)}, {"_ZN2rx18IntegerCallbackForEy", reinterpret_cast<void*>(CallbackFor)}};
        const auto at = found.find(name);
        return at == found.end() ? nullptr : at->second;
    }
    static void* FindIn(void* library, const char* name) {
        const std::map<std::string, std::uintptr_t> found{{"o9eWRkSL+M4", 0x10}, {"KMcEa+rHsIo", 0x20}, {"JdksQu8pNdQ", 0x30}, {"Wnp1OVcrZgk", 0x40}};
        const auto at = found.find(name);
        return at == found.end() ? nullptr : reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(library) + at->second);
    }
    static bool Read(std::uint64_t address, std::uint64_t& value) {
        if (address < 0x1000) return false;
        std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof(value));
        return true;
    }
    template <typename Visit>
    static void EachVideoLibrary(Visit&& visit) {
        visit(reinterpret_cast<void*>(0x1000));
        visit(reinterpret_cast<void*>(0x2000));
    }
};

bool Expect(const char* what, bool passed) {
    std::printf("%s %s\n", passed ? "ok" : "failed", what);
    if (!passed) std::printf("%s", output.c_str());
    return passed;
}

std::uint64_t Call(std::uint64_t address, std::uint64_t first, std::uint64_t second = 0) {
    std::uint64_t context[16] = {};
    context[7] = first;
    context[6] = second;
    output.clear();
    table[address](context);
    return context[0];
}

}

int main() {
    table = {{0x1010, NativeInit}, {0x2010, NativeInit}, {0x1020, NativeAdd}, {0x1030, NativeFrame}};
    bool passed = Expect("functions found", stop_report::VideoPlayer<Host>::Install() == 4 && table[0x1010] != NativeInit && table[0x2010] != table[0x1010] && !table.contains(0x1040));
    std::uint64_t settings[70] = {};
    for (std::uint64_t index = 0; index < 70; ++index) settings[index] = 0x700000 + index;
    settings[0] = 0x230;
    for (const int word : {2, 3, 4, 5, 7, 8, 9, 10}) settings[word] = 0x400000 + static_cast<std::uint64_t>(word);
    settings[12] = 0;
    std::uint64_t before[70];
    std::memcpy(before, settings, sizeof(before));
    const std::uint64_t result = Call(0x2010, reinterpret_cast<std::uint64_t>(settings));
    bool same = true;
    for (int word = 0; word < 70; ++word) {
        const bool callback = (word >= 2 && word <= 5) || (word >= 7 && word <= 10);
        same = same && received[word] == before[word] + (callback ? 0x10000000 : 0);
    }
    passed = Expect("callbacks converted in a copy", result == 0 && same && std::memcmp(before, settings, sizeof(before)) == 0 && receivedAddress != reinterpret_cast<std::uint64_t>(settings) &&
        output.find(" video callbacks converted 8\n video InitEx returned 0x0\n") != std::string::npos) && passed;
    settings[0] = 0x20;
    Call(0x1010, reinterpret_cast<std::uint64_t>(settings));
    passed = Expect("small settings passed on", receivedAddress == reinterpret_cast<std::uint64_t>(settings) && output.find("converted") == std::string::npos) && passed;
    const char path[] = "movie/opening.mp4";
    passed = Expect("source logged", Call(0x1020, 0x55, reinterpret_cast<std::uint64_t>(path)) == reinterpret_cast<std::uint64_t>(path) && output.starts_with(" video AddSource 0x55 movie/opening.mp4\n")) && passed;
    std::string all;
    for (int call = 0; call < 9; ++call) {
        Call(0x1030, 0x55);
        all += output;
    }
    std::size_t lines = 0;
    for (const char letter : all) lines += letter == '\n';
    passed = Expect("first frame logged once", lines == 7 && all.find("returned 0x1\n") != std::string::npos) && passed;
    std::puts(passed ? "ok video player" : "failed video player");
    return passed ? 0 : 1;
}
