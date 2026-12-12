#ifndef CORE_RECOMPILER_INCLUDE_RX_ATOMIC_HPP
#define CORE_RECOMPILER_INCLUDE_RX_ATOMIC_HPP

#include "rx/Arithmetic.hpp"

#include <cstdint>

namespace rx {

inline bool splitLock = false;

class SplitLockGuard {
public:
    SplitLockGuard() {
        while (__atomic_test_and_set(&splitLock, __ATOMIC_ACQUIRE)) {
            while (__atomic_load_n(&splitLock, __ATOMIC_RELAXED)) {
            }
        }
    }
    ~SplitLockGuard() { __atomic_clear(&splitLock, __ATOMIC_RELEASE); }
    SplitLockGuard(const SplitLockGuard&) = delete;
    SplitLockGuard& operator=(const SplitLockGuard&) = delete;
};

template <typename T>
[[gnu::always_inline]] inline bool Aligned(std::uint64_t address) {
    return (address & (sizeof(T) - 1)) == 0;
}

enum class AtomicOp { Add, Sub, And, Or, Xor };

template <typename T, AtomicOp Op>
[[gnu::always_inline]] inline T AtomicFetch(std::uint64_t address, T value) {
    if (Aligned<T>(address)) {
        T* pointer = reinterpret_cast<T*>(address);
        if constexpr (Op == AtomicOp::Add) return __atomic_fetch_add(pointer, value, __ATOMIC_SEQ_CST);
        if constexpr (Op == AtomicOp::Sub) return __atomic_fetch_sub(pointer, value, __ATOMIC_SEQ_CST);
        if constexpr (Op == AtomicOp::And) return __atomic_fetch_and(pointer, value, __ATOMIC_SEQ_CST);
        if constexpr (Op == AtomicOp::Or) return __atomic_fetch_or(pointer, value, __ATOMIC_SEQ_CST);
        if constexpr (Op == AtomicOp::Xor) return __atomic_fetch_xor(pointer, value, __ATOMIC_SEQ_CST);
    }
    SplitLockGuard guard;
    const T old = Load<T>(address);
    T next = old;
    if constexpr (Op == AtomicOp::Add) next = static_cast<T>(old + value);
    if constexpr (Op == AtomicOp::Sub) next = static_cast<T>(old - value);
    if constexpr (Op == AtomicOp::And) next = static_cast<T>(old & value);
    if constexpr (Op == AtomicOp::Or) next = static_cast<T>(old | value);
    if constexpr (Op == AtomicOp::Xor) next = static_cast<T>(old ^ value);
    Store<T>(address, next);
    return old;
}

template <typename T, typename Update>
[[gnu::always_inline]] inline T AtomicUpdate(std::uint64_t address, Update update) {
    if (Aligned<T>(address)) {
        T* pointer = reinterpret_cast<T*>(address);
        T old = __atomic_load_n(pointer, __ATOMIC_RELAXED);
        while (!__atomic_compare_exchange_n(pointer, &old, update(old), true, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) {
        }
        return old;
    }
    SplitLockGuard guard;
    const T old = Load<T>(address);
    Store<T>(address, update(old));
    return old;
}

template <typename T>
[[gnu::always_inline]] inline T AtomicExchange(std::uint64_t address, T value) {
    if (Aligned<T>(address)) return __atomic_exchange_n(reinterpret_cast<T*>(address), value, __ATOMIC_SEQ_CST);
    SplitLockGuard guard;
    const T old = Load<T>(address);
    Store<T>(address, value);
    return old;
}

template <typename T>
[[gnu::always_inline]] inline T AtomicCompareExchange(std::uint64_t address, T expected, T desired) {
    if (Aligned<T>(address)) {
        T observed = expected;
        __atomic_compare_exchange_n(reinterpret_cast<T*>(address), &observed, desired, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
        return observed;
    }
    SplitLockGuard guard;
    const T old = Load<T>(address);
    if (old == expected) Store<T>(address, desired);
    return old;
}

[[gnu::always_inline]] inline unsigned __int128 AtomicCompareExchange16(std::uint64_t address, unsigned __int128 expected, unsigned __int128 desired) {
    if (Aligned<unsigned __int128>(address)) return __sync_val_compare_and_swap(reinterpret_cast<unsigned __int128*>(address), expected, desired);
    SplitLockGuard guard;
    const auto old = Load<unsigned __int128>(address);
    if (old == expected) Store<unsigned __int128>(address, desired);
    return old;
}

[[gnu::always_inline]] inline void Fence() {
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
}

[[gnu::always_inline]] inline void FenceAcquire() {
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
}

[[gnu::always_inline]] inline void FenceRelease() {
    __atomic_thread_fence(__ATOMIC_RELEASE);
}

}

#endif
