#ifndef CORE_RECOMPILER_INCLUDE_RX_GUESTCONTEXT_HPP
#define CORE_RECOMPILER_INCLUDE_RX_GUESTCONTEXT_HPP

#include <cstddef>
#include <cstdint>

namespace rx {

enum GuestRegister : std::uint32_t {
    Rax,
    Rcx,
    Rdx,
    Rbx,
    Rsp,
    Rbp,
    Rsi,
    Rdi,
    R8,
    R9,
    R10,
    R11,
    R12,
    R13,
    R14,
    R15,
    GuestRegisterCount
};

enum GuestFlag : std::uint64_t {
    CarryFlag = 1ull << 0,
    ParityFlag = 1ull << 2,
    AdjustFlag = 1ull << 4,
    ZeroFlag = 1ull << 6,
    SignFlag = 1ull << 7,
    DirectionFlag = 1ull << 10,
    OverflowFlag = 1ull << 11,
};

struct alignas(64) GuestContext {
    std::uint64_t gpr[GuestRegisterCount];
    std::uint64_t rip;
    std::uint64_t rflags;
    std::uint64_t fsBase;
    std::uint64_t gsBase;
    std::uint32_t mxcsr;
    std::uint16_t x87Control;
    std::uint16_t x87Status;
    std::uint16_t x87Tag;
    std::uint16_t x87Top;
    std::uint32_t reserved;
    alignas(32) std::uint8_t vector[16][32];
    alignas(16) std::uint8_t x87[8][16];
};

static_assert(offsetof(GuestContext, gpr) == 0);
static_assert(offsetof(GuestContext, rip) == 128);
static_assert(offsetof(GuestContext, vector) % 32 == 0);

using GuestFunction = void (*)(GuestContext*);

struct FunctionEntry {
    std::uint64_t address;
    GuestFunction function;
};

}

#endif
