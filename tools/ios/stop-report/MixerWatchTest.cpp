#include "MixerWatch.hpp"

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
int calls[3] = {};

void NativePan(std::uint64_t* context) { ++calls[0], context[0] = 0; }
void NativeSubmit(std::uint64_t* context) { ++calls[1], context[0] = 0; }
void NativeReverb(std::uint64_t* context) { ++calls[2], context[0] = 0; }
void Register(std::uint64_t address, GuestFunction function) { table[address] = function; }
GuestFunction Lookup(std::uint64_t address) { return table.contains(address) ? table[address] : nullptr; }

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
            if (text.size() > 880) output += "too long\n";
            text.clear();
        }
    };

    static void* Find(const char* name) {
        if (std::strcmp(name, "_ZN2rx12RegisterHostEyPFvPNS_12GuestContextEE") == 0) return reinterpret_cast<void*>(Register);
        return std::strcmp(name, "_ZN2rx10HostLookupEy") == 0 ? reinterpret_cast<void*>(Lookup) : nullptr;
    }
    static void* FindIn(void* library, const char* name) {
        const std::map<std::string, std::uintptr_t> found{{"LA4RCNKnFjg", 0x10}, {"8fe55ktlNVo", 0x20}, {"u70oWo92SYQ", 0x30}};
        const auto at = found.find(name);
        return at == found.end() ? nullptr : reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(library) + at->second);
    }
    static bool Copy(std::uint64_t address, void* bytes, std::uint64_t size) {
        if (address < 0x10000) return false;
        std::memcpy(bytes, reinterpret_cast<const void*>(address), size);
        return true;
    }
    template <typename Visit>
    static void EachMixerLibrary(Visit&& visit) { visit(reinterpret_cast<void*>(0x1000)); }
};

std::uint64_t Address(const void* value) { return reinterpret_cast<std::uint64_t>(value); }

bool Expect(const char* what, bool passed) {
    std::printf("%s %s\n", passed ? "ok" : "failed", what);
    if (!passed) std::printf("%s", output.c_str());
    return passed;
}

bool Has(const std::string& part) { return output.find(part) != std::string::npos; }

std::size_t Count(const std::string& part) {
    std::size_t count = 0;
    for (std::size_t at = 0; (at = output.find(part, at)) != std::string::npos; at += part.size()) ++count;
    return count;
}

}

int main() {
    table = {{0x1010, NativePan}, {0x1020, NativeSubmit}, {0x1030, NativeReverb}};
    bool passed = Expect("mixer found", stop_report::MixerWatch<Host>::Install() == 3 && stop_report::MixerWatch<Host>::Install() == 0 && table[0x1010] != NativePan);
    std::vector<std::vector<std::uint32_t>> sounds(3, std::vector<std::uint32_t>(4096));
    std::vector<std::uint32_t> parameters(64);
    std::vector<std::uint32_t> matrix(256);
    parameters[0] = 1;
    parameters[31] = 0x3f800000;
    matrix[0] = 0x3f000000;
    matrix[40] = 0x3e800000;
    std::vector<std::uint64_t> sources{Address(sounds[0].data()), Address(sounds[1].data()), Address(sounds[2].data())};
    std::vector<std::uint64_t> parameterList(3, Address(parameters.data()));
    std::vector<std::uint64_t> matrixList(3, Address(matrix.data()));
    std::vector<std::uint64_t> outputs{0x7000000100, 0x7000000900};
    std::uint64_t stack[] = {0, Address(parameterList.data()), Address(matrixList.data()), 0, Address(outputs.data())};
    const auto pan = [&](int times) {
        output.clear();
        for (int time = 0; time < times; ++time) {
            std::uint64_t context[16] = {};
            context[7] = 0x20000;
            context[6] = sources.size();
            context[2] = Address(sources.data());
            context[1] = 1;
            context[8] = 0;
            context[9] = 2;
            context[4] = Address(stack);
            table[0x1010](context);
        }
    };
    pan(1);
    passed = Expect("silent call", Has(" mixer call 1 sources 3 with sound 0 source mode 1 output mode 0 channels 2\n mixer inputs none\n mixer outputs 0x7000000100 0x7000000900\n mixer source 0 at") &&
        Has(" mixer parameters 0 word 0: 0x1 0x0") && Has(" 0x3f800000\n mixer matrix 0 word 0: 0x3f000000") && Has(" mixer matrix 0 word 32: 0x0 0x0 0x0 0x0 0x0 0x0 0x0 0x0 0x3e800000\n") && Has(" mixer calls 1 last result 0x0 written with sound 0\n")) && passed;
    pan(9);
    passed = Expect("quiet afterwards", Count(" mixer call ") == 1 && calls[0] == 10) && passed;
    sounds[1][200] = 0x3f123456;
    sounds[1][1023] = 0xbf000000;
    sounds[2][5] = 0x80000000;
    pan(10);
    passed = Expect("calls with sound", Count(" mixer call ") == 4 && Has(" with sound 1 source") && Count(" mixer source 1 at") == 4 && !Has(" mixer source 0 at") && !Has(" mixer source 2 at") && Has(" last sound word 1024 words:")) && passed;
    pan(12000);
    passed = Expect("limited", Count(" mixer call ") == 20 && calls[0] == 12020 && !Has("too long") && output.size() < 200000) && passed;
    pan(9000);
    passed = Expect("stops writing", Count(" mixer call ") == 0) && passed;
    output.clear();
    const std::uint64_t batch[] = {0x7200000000, 0x120, 0x4000};
    const std::uint64_t batches[] = {Address(batch)};
    std::uint64_t context[16] = {};
    context[2] = Address(batches);
    table[0x1020](context);
    passed = Expect("batches", output == " mixer batches 1 mode 0 result 0x0 commands at 0x7200000000 bytes 288 of 16384\n" && calls[1] == 1) && passed;
    output.clear();
    context[6] = 1;
    context[2] = Address(parameters.data());
    context[1] = 2;
    table[0x1030](context);
    passed = Expect("reverb", output.starts_with(" mixer reverb calls 1 mode 1 outputs 2\n mixer reverb input 1 word 0: 0x1 ") && calls[2] == 1) && passed;
    std::puts(passed ? "ok mixer watch" : "failed mixer watch");
    return passed ? 0 : 1;
}
