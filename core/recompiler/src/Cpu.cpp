#include "rx/Cpu.hpp"

#include <chrono>
#include <cstring>

#if defined(__APPLE__)
#include <mach/mach_time.h>
#endif

namespace rx {
namespace {

constexpr std::uint32_t Bit(unsigned index) {
    return 1u << index;
}

constexpr std::uint32_t Signature = 0x00840F70;
constexpr std::uint32_t Leaf1Ecx = Bit(0) | Bit(9) | Bit(12) | Bit(13) | Bit(19) | Bit(20) | Bit(23) | Bit(26) | Bit(27) | Bit(28) | Bit(29);
constexpr std::uint32_t Leaf1Edx = Bit(0) | Bit(3) | Bit(4) | Bit(5) | Bit(6) | Bit(8) | Bit(11) | Bit(13) | Bit(15) | Bit(16) | Bit(17) | Bit(19) | Bit(23) |
    Bit(24) | Bit(25) | Bit(26) | Bit(28);
constexpr std::uint32_t Leaf7Ebx = Bit(3) | Bit(5) | Bit(8);
constexpr std::uint32_t Extended1Ecx = Bit(0) | Bit(5) | Bit(8);
constexpr std::uint32_t Extended1Edx = Bit(11) | Bit(20) | Bit(26) | Bit(27) | Bit(29);
constexpr char Brand[49] = "AMD Custom Zen 2 (RecompileX)                   ";

std::uint32_t Word(const char* text) {
    std::uint32_t value;
    std::memcpy(&value, text, sizeof(value));
    return value;
}

}

std::array<std::uint32_t, 4> GuestCpuid(std::uint32_t leaf, std::uint32_t subleaf) {
    switch (leaf) {
    case 0x00000000: return {0x0000000D, Word("Auth"), Word("cAMD"), Word("enti")};
    case 0x00000001: return {Signature, 0x00100800, Leaf1Ecx, Leaf1Edx};
    case 0x00000007: return subleaf == 0 ? std::array<std::uint32_t, 4>{0, Leaf7Ebx, 0, 0} : std::array<std::uint32_t, 4>{0, 0, 0, 0};
    case 0x0000000D:
        if (subleaf == 0) return {0x7, 0x340, 0x340, 0};
        if (subleaf == 2) return {0x100, 0x240, 0, 0};
        return {0, 0, 0, 0};
    case 0x80000000: return {0x80000008, Word("Auth"), Word("cAMD"), Word("enti")};
    case 0x80000001: return {Signature, 0, Extended1Ecx, Extended1Edx};
    case 0x80000002:
    case 0x80000003:
    case 0x80000004: {
        const char* part = Brand + (leaf - 0x80000002) * 16;
        return {Word(part), Word(part + 4), Word(part + 8), Word(part + 12)};
    }
    case 0x80000007: return {0, 0, 0, Bit(8)};
    case 0x80000008: return {0x00003030, 0, 0x0000400F, 0};
    default: return {0, 0, 0, 0};
    }
}

std::uint64_t GuestXgetbv(std::uint32_t index) {
    return index == 0 ? 0x7 : 0;
}

std::uint64_t GuestReadTsc() {
#if defined(__APPLE__)
    return mach_absolute_time();
#elif defined(__x86_64__)
    return __builtin_ia32_rdtsc();
#else
    return static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
#endif
}

}
