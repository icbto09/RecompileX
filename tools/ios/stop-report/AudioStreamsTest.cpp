#include "AudioStreams.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

std::string output;
const void* replacement = nullptr;
int opens = 0;
bool found = true;

int Open(const void*, void*, void*, void*, const void*, std::uint32_t options, void**) { return ++opens, static_cast<int>(options); }

struct Host {
    struct Line {
        std::string text;
        void Text(const char* value) { text += value; }
        void Decimal(std::uint64_t value) { text += " " + std::to_string(value); }
        void Write() {
            output += text + "\n";
            text.clear();
        }
    };

    static void* Find(const char* name) { return found && std::strcmp(name, "AudioQueueNewOutput") == 0 ? reinterpret_cast<void*>(Open) : nullptr; }
    static const void* DriverName();
    static bool RedirectOpen(const void* function) { return replacement = function, true; }
};

using Streams = stop_report::AudioStreams<Host>;

alignas(4096) struct {
    std::uint32_t code[1024];
    std::uint64_t before[16];
    std::uint64_t name;
    std::uint64_t others[16];
    std::uint32_t flags[6];
} library = {};

const void* Host::DriverName() { return library.code; }

bool Expect(const char* what, bool passed) {
    std::printf("%s %s\n", passed ? "ok" : "failed", what);
    if (!passed) std::printf("%s", output.c_str());
    return passed;
}

}

int main() {
    const std::uint32_t phone[] = {0xd00006a8, 0xf9404100, 0xd65f03c0};
    bool passed = Expect("address in the phone's library", Streams::LoadedAddress(phone, 0x290e8) == 0xff080);
    const std::uint32_t backwards[] = {0xf0ffffe8, 0xf9400100};
    passed = Expect("address before the code", Streams::LoadedAddress(backwards, 0x5010) == 0x4000) && passed;
    const std::uint32_t others[] = {0xd503201f, 0xf9404100};
    passed = Expect("other code refused", Streams::LoadedAddress(others, 0x5010) == 0) && passed;
    std::uint32_t flags[] = {1, 1, 1, 1, 0, 1};
    passed = Expect("flag changed", Streams::AllowSeveral(flags) && flags[2] == 0 && flags[3] == 1 && !Streams::AllowSeveral(flags)) && passed;
    std::uint32_t wrong[] = {1, 1, 1, 0, 0, 1};
    passed = Expect("other flags unchanged", !Streams::AllowSeveral(wrong) && wrong[2] == 1) && passed;
    found = false;
    passed = Expect("missing function", !Streams::Install() && replacement == nullptr) && passed;
    found = true;
    const auto offset = static_cast<std::uint32_t>(reinterpret_cast<std::uint8_t*>(&library.name) - reinterpret_cast<std::uint8_t*>(&library) - 4096);
    library.code[0] = 0xb0000008;
    library.code[1] = 0xf9400100 | offset / 8 << 10;
    const std::uint32_t started[] = {1, 1, 1, 1, 0, 1};
    std::memcpy(library.flags, started, sizeof(started));
    passed = Expect("installed", Streams::Install() && replacement != nullptr) && passed;
    const auto open = reinterpret_cast<int (*)(const void*, void*, void*, void*, const void*, std::uint32_t, void**)>(reinterpret_cast<std::uintptr_t>(replacement));
    passed = Expect("streams opened", open(nullptr, nullptr, nullptr, nullptr, nullptr, 0, nullptr) == 0 && open(nullptr, nullptr, nullptr, nullptr, nullptr, 7, nullptr) == 7 && opens == 2 && library.flags[2] == 0 &&
        output == " several audio streams allowed\n audio stream 1 opened with 0\n audio stream 2 opened with 7\n") && passed;
    std::puts(passed ? "ok audio streams" : "failed audio streams");
    return passed ? 0 : 1;
}
