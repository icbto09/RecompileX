#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_GUARDEDWRITERING_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_GUARDEDWRITERING_HPP

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace GuestWriteWatch {

class GuardedWriteRing {
public:
    static constexpr std::size_t Slots = 4096;
    static constexpr std::uintptr_t BlockBytes = 65536;

    void Note(std::uintptr_t page) {
        const auto block = page & ~(BlockBytes - 1);
        const auto at = _count.load(std::memory_order_relaxed);
        if (at != 0 && _blocks[(at - 1) % Slots] == block && _taken != at) return;
        _blocks[at % Slots] = block;
        _count.store(at + 1, std::memory_order_release);
    }

    std::uint64_t Count() const {
        return _count.load(std::memory_order_acquire);
    }

    bool Take(std::uint64_t& seen, std::uintptr_t* blocks, std::size_t capacity, std::size_t& count) {
        const auto noted = _count.load(std::memory_order_relaxed);
        const auto missed = noted - seen;
        count = 0;
        const bool whole = missed <= Slots && missed <= capacity;
        if (whole) {
            for (auto at = seen; at < noted; ++at) blocks[count++] = _blocks[at % Slots];
        }
        seen = noted;
        _taken = noted;
        return whole;
    }

private:
    std::array<std::uintptr_t, Slots> _blocks{};
    std::atomic<std::uint64_t> _count{0};
    std::uint64_t _taken = 0;
};

}

#endif
