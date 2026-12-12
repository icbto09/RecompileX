#ifndef CORE_RECOMPILER_INCLUDE_RX_RUNTIME_HPP
#define CORE_RECOMPILER_INCLUDE_RX_RUNTIME_HPP

#include "rx/GuestContext.hpp"

#include <cstdint>
#include <cstring>

namespace rx {

struct V128 {
    std::uint64_t lo;
    std::uint64_t hi;
};

template <typename T>
[[gnu::always_inline]] inline T Load(std::uint64_t address) {
    T value;
    std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof(value));
    return value;
}

template <typename T>
[[gnu::always_inline]] inline void Store(std::uint64_t address, T value) {
    std::memcpy(reinterpret_cast<void*>(address), &value, sizeof(value));
}

template <typename T>
[[gnu::always_inline]] inline T LoadShared(std::uint64_t address) {
#if defined(RX_RELAXED_MEMORY)
    return Load<T>(address);
#else
    if ((address & (sizeof(T) - 1)) == 0) return __atomic_load_n(reinterpret_cast<const T*>(address), __ATOMIC_ACQUIRE);
    const T value = Load<T>(address);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    return value;
#endif
}

template <typename T>
[[gnu::always_inline]] inline void StoreShared(std::uint64_t address, T value) {
#if defined(RX_RELAXED_MEMORY)
    Store<T>(address, value);
#else
    if ((address & (sizeof(T) - 1)) == 0) {
        __atomic_store_n(reinterpret_cast<T*>(address), value, __ATOMIC_RELEASE);
        return;
    }
    __atomic_thread_fence(__ATOMIC_RELEASE);
    Store<T>(address, value);
#endif
}

[[gnu::always_inline]] inline V128 LoadVector(std::uint64_t address) {
    V128 value;
    std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof(value));
    return value;
}

[[gnu::always_inline]] inline void StoreVector(std::uint64_t address, V128 value) {
    std::memcpy(reinterpret_cast<void*>(address), &value, sizeof(value));
}

[[gnu::always_inline]] inline V128 ContextVector(const GuestContext* context, int index) {
    V128 value;
    std::memcpy(&value, context->vector[index], sizeof(value));
    return value;
}

[[gnu::always_inline]] inline void SetContextVector(GuestContext* context, int index, V128 value) {
    std::memcpy(context->vector[index], &value, sizeof(value));
}

[[gnu::always_inline]] inline V128 ContextUpper(const GuestContext* context, int index) {
    V128 value;
    std::memcpy(&value, context->vector[index] + 16, sizeof(value));
    return value;
}

[[gnu::always_inline]] inline void SetContextUpper(GuestContext* context, int index, V128 value) {
    std::memcpy(context->vector[index] + 16, &value, sizeof(value));
}

[[gnu::always_inline]] inline bool EvenParity(std::uint64_t value) {
    return (__builtin_popcount(static_cast<unsigned>(value & 0xFF)) & 1) == 0;
}

[[gnu::always_inline]] inline std::uint64_t PackFlags(bool carry, bool parity, bool adjust, bool zero, bool sign, bool overflow) {
    return 0x2 | (carry ? CarryFlag : 0) | (parity ? ParityFlag : 0) | (adjust ? AdjustFlag : 0) | (zero ? ZeroFlag : 0) |
        (sign ? SignFlag : 0) | (overflow ? OverflowFlag : 0);
}

[[noreturn]] void Unimplemented(GuestContext* context, std::uint64_t address, const char* instruction);
[[noreturn]] void DivideError(GuestContext* context, std::uint64_t address);
[[noreturn]] void UnknownTarget(GuestContext* context, std::uint64_t address, std::uint64_t target);
GuestFunction HostLookup(std::uint64_t address);
GuestContext* CurrentContext();
void RegisterGuestModule(GuestFunction (*lookup)(std::uint64_t), const std::uint64_t* base);
std::uint64_t ModuleBaseOf(std::uint64_t address);

}

extern "C" std::uint64_t rx_module_base;
extern "C" rx::GuestFunction rx_lookup(std::uint64_t address);

namespace rx {

[[gnu::always_inline]] inline void Dispatch(GuestContext* context, std::uint64_t source, std::uint64_t target) {
    GuestFunction function = rx_lookup(target);
    if (function == nullptr) function = HostLookup(target);
    if (function == nullptr) UnknownTarget(context, source, target);
    function(context);
}

}

#endif
